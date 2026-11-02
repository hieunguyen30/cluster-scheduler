# Design

Decisions and reasoning for cluster-scheduler. Written as the work happens; sections marked
TODO are filled in by later phases.

## 1. Input: Google ClusterData2011_2 trace

### 1.1 Sources and what was verified

The scheduler replays real jobs from Google's 2011 cluster trace (`clusterdata-2011-2`,
CC-BY 4.0). Every claim below about the trace format was checked against:

* `data/schema.csv`, shipped with the trace (the format document calls it "the definitive
  specification" of column order), and
* *Google cluster-usage traces: format + schema*, C. Reiss, J. Wilkes, J. Hellerstein, version
  of 2013-05-06, revised 2014-11-17 for trace version 2.1 (linked from the trace's
  `ClusterData2011_2.md` page).

| Fact | Value | Source |
|---|---|---|
| Timestamp unit | microseconds, counted from 600 s before the trace period starts | format doc, "Time and timestamps" |
| Special times | `0` = happened before the trace window; `2^63-1` = after it | format doc |
| Machine event types | ADD 0, REMOVE 1, UPDATE 2 | format doc, "Machine events" |
| Task event types | SUBMIT 0, SCHEDULE 1, EVICT 2, FAIL 3, FINISH 4, KILL 5, LOST 6, UPDATE_PENDING 7, UPDATE_RUNNING 8 | format doc, "Job and task life cycles" |
| Task-events columns used | time 1, missing-info 2, job ID 3, task index 4, machine ID 5, event type 6, priority 9, CPU request 10, memory request 11 | `schema.csv` |
| Machine-events columns used | time 1, machine ID 2, event type 3, CPUs 5, memory 6 | `schema.csv` |
| Resource units | normalized per resource; the largest machine's capacity is 1.0 | format doc, "Resource units" |
| File format | gzip CSV, no header, sorted by time; empty field = no value; same part number = same time range across tables | format doc, "File format" |

**Could not verify / caveats from the document itself:**

* SCHEDULE means "scheduled on a machine. It may not start running immediately due to
  code-shipping time". So SCHEDULE-to-FINISH is an upper bound on execution time, not an exact
  runtime. The trace has no "started running" event.
* REMOVE "can occur due to failures or maintenance"; the trace does not say which. This project
  treats every REMOVE as a failure, which overstates failures (planned maintenance would drain
  machines gracefully).
* Request fields are optional (empty allowed), and a CPU request of 0 is legitimate in the
  trace ("tasks with brief latency-insensitive CPU bursts might usefully run with a requested
  CPU allocation of 0"). See 1.4 for how both are handled.
* Some records are synthesized by Google to fill gaps (non-empty "missing info" field); a
  synthesized termination time (`NO_SNAPSHOT_OR_TRANSITION`) is "a pessimistic upper bound".
  These are kept and counted, not removed.
* No `2^63-1` timestamps occur in the parts used (measured, see 1.3).

### 1.2 What a "job" is here

The trace has jobs made of tasks; each task is placed on one machine with its own request.
**One task of the trace = one job in this scheduler** (keyed by `(trace job ID, task index)`).
The trace's own placement (machine ID column) is ignored: this scheduler makes its own
placement decisions. Priority (column 9) is parsed and stored but **not used**: the scheduler is
FIFO and does not preempt.

### 1.3 Windows (chosen before any results)

Task-event files are split into 500 parts covering consecutive time ranges. Measured with
`scripts/trace_inspect.py`:

| Window | Submissions from | Finishes looked up in | Time range of the submission part | Machine REMOVE events in range |
|---|---|---|---|---|
| A | task_events part 1 | parts 1-2 | 5611.8 s - 10622.4 s (83.5 min) | 14 (13 distinct machines) |
| B | part 4 | parts 4-5 | 20646.2 s - 25655.5 s (83.5 min) | 13 (13 distinct machines) |
| C | part 7 | parts 7-8 | 35678.4 s - 40689.1 s (83.5 min) | 19 (18 distinct machines) |

Part 0 is skipped: 277,321 of its events have timestamp 0, i.e. tasks that were already running
or submitted before the trace started, so their submit times are unknown. The REMOVE counts
match the counts in the project brief (A 14, B 13, C 19) under the verified mapping REMOVE = 1.

### 1.4 Filtering, and the bias it introduces

A task is replayed only if:

1. its first event in the submission part is a SUBMIT (otherwise it existed before the window),
   and it does not appear at all in the part before (to exclude resubmissions of older tasks);
2. it reaches FINISH within the submission part or the following part; the runtime is taken from
   its final attempt, last SCHEDULE to FINISH;
3. it has a CPU and a memory request on some event up to that final SCHEDULE.

**Bias:** rule 2 drops every task that runs longer than the remaining window plus one more part
(at most about 167 minutes, less for tasks submitted late in the window). The replayed workload
is therefore skewed towards short tasks, and long-running services (a large share of Google's
real load) are absent. Tasks that end in FAIL, KILL or LOST are also dropped, because the trace
gives no runtime for work that would have completed. Exact kept and dropped counts per reason:
see section 2.4.

## 2. Trace loader and replay

### 2.1 Shape

```
data/*.csv.gz --> TraceSource (interface) --> TraceWindow --> replay_builder --> sim::ReplayInput
                   GoogleTraceSource             jobs, machines,     sample M machines,       |
                   (zlib streaming, one pass     machine events,     compress time,           v
                    per file)                    LoadStats           drop jobs that fit    RunReplay: ClusterState +
                                                                      no sampled machine   Scheduler + PlacementPolicy
```

* `TraceSource::Load()` is the only interface the harness uses. `GoogleTraceSource` is the
  Google implementation; an Alibaba loader would be another class producing the same
  `TraceWindow` (jobs with submit time, runtime, normalized request; machines; machine events).
* Files are streamed with zlib (`gzgets`), one pass each: the previous part (keys only), the
  submission part, the finish part, then `machine_events` up to the last finish timestamp.
* The replay engine (`src/sim/replay.cpp`) is a discrete-event simulation on a virtual
  microsecond clock that calls the production `ClusterState`, `Scheduler` and policies; it replaced
  the synthetic job generator as the benchmark input (`trace_bench`). The synthetic generator is
  kept only for the older simulator tests.

### 2.2 Event handling (per task, in time order)

| Event | Handling |
|---|---|
| SUBMIT | first one = the job's submit time; a later one revives the task after EVICT/FAIL/KILL |
| SCHEDULE | starts an attempt; the CPU/memory request and priority in force now belong to that attempt |
| FINISH | ends the task; runtime = FINISH - last SCHEDULE (the successful attempt only) |
| EVICT | the attempt ended because Google's scheduler preempted it or its machine went away. If the task is resubmitted and FINISHes, it is kept with the final attempt's runtime; otherwise dropped |
| FAIL | same as EVICT: kept only if a later attempt FINISHes (application failures are not replayed) |
| KILL, LOST | dropped unless a later attempt FINISHes: there is no runtime for work that never completed |
| UPDATE_PENDING / UPDATE_RUNNING | update the request; the value at the final SCHEDULE is used |

Why: the replay measures *this* scheduler's placement. Google's own evictions and the work
wasted by them are artefacts of Google's scheduler (priorities, over-commit), which this FIFO,
non-preemptive scheduler does not model, so only the successful attempt's runtime is replayed.

### 2.3 Units, time and priority

* **Requests are normalized**, not cores or GB: 1.0 is the largest machine's capacity for that
  resource. The scheduler counts integers, so 1.0 = 1,000,000 units. A CPU request of 0 is legal in
  the trace; it is raised to 1 unit (counted: 109 / 109 / 119 tasks in A / B / C).
* **Runtime** is SCHEDULE-to-FINISH, which includes code-shipping time (see 1.1): an upper bound.
* **Time compression** is a factor F (`--compression`, default 60): every trace time and runtime is
  divided by F. In the simulator this only matters for failure detection, whose settings (heartbeat
  1 s, SUSPECT 3 s, DEAD 5 s) are real-system values in replay time; in trace time they are F times
  longer (section 4).
* **Priority** is parsed and stored but **ignored**: the scheduler is strict FIFO with no
  preemption, so a replay cannot reproduce Google's priority-driven evictions.

### 2.4 What the loader keeps (measured, `trace_bench`)

| | A | B | C |
|---|---|---|---|
| tasks first seen in the submission part | 25,006 | 41,434 | 63,865 |
| **kept** | **13,891** | **21,305** | **12,570** |
| dropped: also seen in the previous part (older task) | 7,603 | 8,960 | 15,846 |
| dropped: first event in window not SUBMIT (older task) | 0 | 2,731 | 19,748 |
| dropped: ended KILL | 2,692 | 6,173 | 3,100 |
| dropped: ended FAIL | 32 | 14 | 7 |
| dropped: ended EVICT (never rescheduled) | 0 | 1 | 0 |
| dropped: no FINISH in window + next part (still running) | 788 | 2,250 | 12,594 |
| dropped: no request | 0 | 0 | 0 |
| kept after at least one EVICT / FAIL | 17 / 58 | 18 / 13 | 184 / 26 |

The KILL and still-running rows are the bias from section 1.4 in numbers: in window C, 12,594
tasks were still running ~167 minutes later and are absent from the replay.

Known residual: a task submitted two or more parts before the window that is resubmitted inside
it would pass rule 1; only the immediately preceding part is checked.

## 3. Placement benchmark

### 3.1 Policies

All four see the same FIFO queue and only choose *where* the head job goes; only ALIVE machines
with room for the request are candidates.

| Policy | Choice among machines that fit | Ties |
|---|---|---|
| round-robin | first fit at or after a rotating cursor | cursor order |
| first-fit | first in registration order | n/a |
| least-loaded | lowest current dominant share, max(cpu_alloc/cpu_cap, mem_alloc/mem_cap) | lowest id |
| best-fit (mine) | lowest normalized leftover after placement, leftover_cpu/cpu_cap + leftover_mem/mem_cap | lowest id |

### 3.2 How M (machines in the sample) was chosen

A few thousand short tasks on all ~12,500 machines would leave every policy idle and identical,
so each replay uses a sample of M machines.

1. **First attempt (rejected): offered load.** Choosing M so that
   sum(request x runtime) / (window x capacity) = 0.85 gave a *measured* utilization of only
   0.46 / 0.68 / 0.63 in A / B / C: much of a window's work runs past the window's end and
   arrivals are bursty, so offered load overstates in-window load.
2. **Second attempt (rejected): calibrate to 80% measured utilization.** This picked M = 44 (A)
   and M = 13 (B: only the removed machines) with median waits of 3-5 hours. The sweep below shows
   why: with a strict FIFO queue, head-of-line blocking caps in-window utilization at about 0.73
   (A) and 0.75 (B) however overloaded the cluster is, so pushing for 80% only grows the queue.
3. **Chosen: the largest M at which first-fit still reaches 70% utilization of the bottleneck
   resource** (the least overloaded point inside the requested 70-90% band), found by bisection
   per window and per seed. First-fit is used for calibration, not best-fit, so the policy under
   test does not choose its own operating point. The same M is then used for all four policies.

Sweep with first-fit, seed 1 (`scripts/trace_sweep.sh`, excerpt; bottleneck in bold):

| Window | M | CPU util | memory util | wait p50 (s) | wait p95 (s) |
|---|---|---|---|---|---|
| A | 50 | **0.728** | 0.724 | 10,308 | 34,489 |
| A | 80 | **0.698** | 0.606 | 2,833 | 20,209 |
| A | 150 | **0.623** | 0.482 | 796 | 9,362 |
| A | 300 | **0.539** | 0.361 | 0 | 2,132 |
| B | 50 | **0.742** | 0.669 | 4,763 | 6,026 |
| B | 100 | 0.675 | **0.707** | 1,143 | 1,677 |
| B | 150 | 0.524 | **0.536** | 142 | 674 |
| C | 100 | **0.899** | 0.554 | 1,843 | 4,495 |
| C | 150 | **0.828** | 0.503 | 61 | 1,399 |
| C | 200 | **0.643** | 0.389 | 0 | 176 |

Because the chosen points are heavily loaded in A and B, a sensitivity run at fixed lighter M is
reported too (BENCHMARKS.md); the conclusion depends on it.

### 3.3 Sampling and the failure-rate bias

Every machine REMOVEd during the window is in the sample (so Phase 3 sees all real removals); the
rest are drawn uniformly, with a seeded shuffle, from machines up at the window start. Machines
that first appear mid-window are not used as filler.

Removals that hit the sample: all of them, **A 14 REMOVE events on 13 machines, B 13 on 13,
C 19 on 18**. This raises the failure rate far above the real cluster's: in window A, 13 of
12,476 machines (0.10%) were removed in the real cluster, but 13 of 96 (13.5%) in the seed-1
sample, about 130 times more. The ratios for B and C are about 110x (13/114) and 70x (18/185).
Placement results (Phase 2) run with failures off, so this only affects Phase 3.

### 3.4 Findings and a hypothesis (not yet tested)

Measured (BENCHMARKS.md): best-fit does not win on this trace. It is worst in window B (memory is
the bottleneck there) at every loaded setting, slightly worse in A, and best on tail wait in C at
one load only.

Hypothesis, **not measured**: under memory pressure, best-fit concentrates tasks so machines run
out of one resource while the other is left over; strict FIFO then waits for a single machine with
both, whereas spreading keeps per-machine headroom balanced. Testing it needs a stranded-capacity
metric (free CPU on memory-exhausted machines and the reverse). The aggregate fragmentation metric
does not help: it read 1.000 for every policy, because with ~100 machines the head task always fits
in the aggregate free capacity.

## 4. Failure recovery on real events (TODO, Phase 3)

## 5. System overview and decisions (TODO, Phase 4)
