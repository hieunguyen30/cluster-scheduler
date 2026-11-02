# Design

Decisions and reasoning for cluster-scheduler, written as the work happened.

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
   and M = 13 (B: only the removed machines) with median waits of 3-5 hours (measured before the
   registration-order fix in BUGS.md, which shifts these points slightly). The sweep below shows
   why. In B, 80% is never reached: even with 20 machines the bottleneck stays at 0.74, because
   with a strict FIFO queue a blocked head task leaves capacity idle however long the queue is.
   In A, 80% is only reached at M of about 40 (memory-bound), where the median wait is 3.4 hours
   and the 83.5-minute window takes 15 hours to drain.
3. **Chosen: the largest M at which first-fit still reaches 70% utilization of the bottleneck
   resource** (the least overloaded point inside the requested 70-90% band), found by bisection
   per window and per seed. First-fit is used for calibration, not best-fit, so the policy under
   test does not choose its own operating point. The same M is then used for all four policies.

Sweep with first-fit, seed 1 (`scripts/trace_sweep.sh`, full output in `results/trace_sweep.txt`;
bottleneck in bold):

| Window | M | CPU util | memory util | wait p50 (s) | wait p95 (s) |
|---|---|---|---|---|---|
| A | 20 | 0.645 | **0.918** | 30,871 | 92,419 |
| A | 40 | 0.710 | **0.824** | 12,407 | 44,483 |
| A | 80 | **0.692** | 0.603 | 2,834 | 20,243 |
| A | 150 | **0.623** | 0.482 | 795 | 9,289 |
| A | 300 | **0.544** | 0.362 | 0 | 2,074 |
| B | 20 | **0.740** | 0.708 | 13,298 | 19,502 |
| B | 50 | **0.742** | 0.670 | 4,752 | 6,006 |
| B | 100 | 0.682 | **0.715** | 1,097 | 1,649 |
| B | 150 | 0.524 | **0.536** | 136 | 659 |
| C | 100 | **0.900** | 0.554 | 1,843 | 4,502 |
| C | 150 | **0.826** | 0.502 | 80 | 1,404 |
| C | 200 | **0.643** | 0.389 | 0 | 231 |

Because the chosen points are heavily loaded in A and B, a sensitivity run at fixed lighter M is
reported too (BENCHMARKS.md); the conclusion depends on it.

### 3.3 Sampling and the failure-rate bias

Every machine REMOVEd during the window is in the sample (so Phase 3 sees all real removals); the
rest are drawn uniformly, with a seeded shuffle, from machines up at the window start. Machines
that first appear mid-window are not used as filler.

Removals that hit the sample: all of them, **A 14 REMOVE events on 13 machines, B 13 on 13,
C 19 on 18**. This raises the failure rate far above the real cluster's: in window A, 13 of
12,476 machines (0.10%) were removed in the real cluster, but 13 of 94 (13.8%) in the seed-1
sample, about 130 times more. The ratios for B and C are about 160x (13/79) and 70x (18/185).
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

## 4. Failure recovery on real events

### 4.1 How recovery works

* **State persistence.** Every state change (submit, assign, finish, lost, cancel, register) is a
  record appended to a write-ahead log and fsynced *before* it is applied in memory or
  acknowledged. After a control-plane crash the log is replayed through the same apply function, so
  the rebuilt state equals the state before the crash. Workers are then marked "unknown" and must
  re-register, reporting what they still run.
* **Failure detection.** Every worker heartbeats every 1 s. After 3 s of silence it is SUSPECT
  (keeps its jobs, gets no new ones); after 5 s it is DEAD. The detector also measures its own
  lateness and credits time when the control plane itself was stalled (docs/BUGS.md, 2026-10-12).
* **Recovery.** Declaring a worker DEAD writes one LOST record per job it held (one atomic batch).
  Each lost job goes back to the *front* of the FIFO queue with its attempt count incremented, or
  to FAILED once attempts are exhausted (10 in the trace replay; never reached).
* **Deduplicating reruns.** Two fences: every registration gets a new *epoch* (a worker that comes
  back must re-register; its stale heartbeats are rejected), and every assignment gets a new
  *generation*. A completion is committed only if it names the job's current generation and the
  worker it is assigned to, so a late result from a killed or superseded attempt is ignored. The
  design is at-least-once *execution* (a job can run twice if a worker is only partitioned) with
  exactly one *committed* completion.

### 4.2 Mapping the trace's events onto it

| Trace event (sampled machine) | Replay |
|---|---|
| REMOVE inside the window | the machine stops heartbeating; its running attempts die (their completions are dropped). The detector declares it DEAD by the normal thresholds |
| ADD after a REMOVE (up to the end of the finish part) | the machine re-registers with nothing running: a new epoch; anything still assigned to it is LOST at registration (if it was not yet declared DEAD) |
| UPDATE (capacity change) | ignored, counted (1 per window) |

Placements made onto a removed machine before it is detected are lost too (the trace replay
counts them as "attempts placed on a dead machine").

**Timeouts and compression.** Heartbeat/SUSPECT/DEAD are real-system settings (1 s / 3 s / 5 s) in
replay time. Replaying the trace compressed by F means that, measured in trace time, detection is
F times slower: with F = 60, a removal is detected about 4.6 min of trace time later. Recovery
time is therefore mostly a property of these settings, not of the policy, and is reported that
way (BENCHMARKS section 2).

### 4.3 What is measured, and how

| Metric | Definition |
|---|---|
| running attempts killed | attempts running on a machine at the moment it was removed |
| attempts on a dead machine | placements onto a removed but not yet detected machine |
| jobs rerun | jobs with more than one attempt |
| wasted partial work | sum over killed attempts of (removal time - attempt start); also weighted by the normalized CPU request |
| extra queue wait | sum over reruns of (requeue time - next placement time) |
| recovery time | per lost attempt, from the moment its work died to the moment it runs again |
| exactly once | FINISH records committed to the journal, counted per job; must be exactly 1 for every completed job |

`RandomFailuresNeverProduceTwoCompletions` (10 seeds of random removals and re-adds) and the
real-trace runs both check that no job ever commits two FINISH records.

### 4.4 Bias and limits

* Every removal is treated as a crash, although some were probably maintenance.
* The sample contains every removed machine, so failures are 70-160 times more frequent than in
  the real cluster (section 3.3); the absolute counts are large for that reason.
* The replay exercises the failure *logic* in `ClusterState`, not the gRPC transport or WAL disk
  I/O; those were tested on real processes earlier (worker kills, frozen agents, control-plane
  `kill -9`, black-holed connections).

## 5. System overview and decisions

### 5.1 Diagram

```mermaid
flowchart LR
  subgraph clients
    CLI[cschedctl / csched_loadgen]
  end
  subgraph control["csched_control (one process, one mutex)"]
    API[gRPC handlers] --> CS[(ClusterState<br/>jobs, workers, FIFO queue)]
    SCH[scheduler thread<br/>PlacementPolicy] --> CS
    DET[failure detector thread] --> CS
    CS -->|append + fdatasync<br/>before apply| WAL[(write-ahead log)]
    CS --> MET[/metrics/]
  end
  CLI -->|Submit / Get / List / Cancel| API
  W1[csched_worker] <-->|Register / Heartbeat<br/>replies: assignments, kills, acks| API
  W2[csched_worker] <--> API
  subgraph replay["trace replay (trace_bench)"]
    TR[(data/*.csv.gz)] --> TS[TraceSource<br/>GoogleTraceSource] --> RB[replay_builder<br/>sample M, compress time] --> RE[replay engine<br/>virtual clock]
  end
  RE -->|same code| CS
```

### 5.2 Data flow

* **Live system:** a client submits a job; the handler validates it, appends a SUBMIT record to the
  WAL (fsync), applies it, replies. The scheduler thread wakes, takes the queue head and asks the
  policy for a machine; an ASSIGN record is journaled and applied. The worker learns about the
  assignment in its next heartbeat reply, runs it as a subprocess, reports RUNNING and later the
  result in heartbeats until acknowledged; a FINISH record is journaled only if the result's
  generation is current.
* **Trace replay:** `GoogleTraceSource` streams task and machine events, keeps tasks that are
  submitted and finished in the window, and produces jobs (submit time, runtime, normalized
  request), machines and machine events. `replay_builder` samples M machines and compresses time.
  The replay engine turns arrivals, completions, heartbeats, detector ticks and machine REMOVE/ADD
  into calls on the same `ClusterState`, `Scheduler` and policies, with an in-memory journal that
  counts committed FINISH records.

### 5.3 Decisions and trade-offs

| Decision | Alternative | Why this one, and what it costs |
|---|---|---|
| One coarse mutex around all state | fine-grained locks, sharded state | every multi-step transition is trivially atomic; costs throughput (fsync runs under it) and lets a slow fsync freeze heartbeat handling (mitigated by detector self-monitoring) |
| Journal every mutation before applying it, replay through the same apply code | snapshot only; apply then log | replay cannot drift from live behaviour; costs one fsync per mutation (~255/s on the test disk) |
| Workers pull work in heartbeat replies | control plane pushes, or watches | idempotent re-sends make lost messages harmless and workers stateless to the control plane; costs up to one heartbeat of dispatch latency |
| Epoch per registration + generation per assignment | leases with clocks | fences zombie workers and zombie results without trusting clocks; gives at-least-once execution with exactly one committed result |
| FIFO head first, then backfill with a one-machine reservation for the head (opt-in, `--backfill reserve`) | strict FIFO; greedy backfill; EASY backfill with runtime estimates | head-of-line blocking dominated waiting time; the reservation needs no runtime estimates and keeps the head from starving; costs a longer worst-case wait than FIFO (section 6). Default stays strict FIFO so earlier results are unchanged |
| Place only on workers with a heartbeat in the last 1.5 s (opt-in, `--fresh-heartbeat-ms`) | wait for SUSPECT (3 s) | keeps new work off a machine that just died; must exceed heartbeat interval + jitter or healthy workers are skipped (section 6) |
| One trace task = one job | one trace job = one gang of tasks | the scheduler places single-machine requests; gang semantics would need all-or-nothing placement |
| Replay only the successful attempt of each task | replay Google's evictions/failures too | evictions are Google-scheduler artefacts (preemption, over-commit) that a FIFO, non-preemptive scheduler cannot reproduce |
| Drop tasks without a FINISH in window + next part | keep them as unbounded jobs | no runtime exists for them; biases the workload towards short tasks (section 1.4) |
| Calibrate M with first-fit to 70% bottleneck utilization | offered load; 80% target | offered load overstated load; 80% needed runaway queues (section 3.2) |
| Include every removed machine in the sample | uniform sample | Phase 3 sees all real removals; raises the failure rate 70-160x |
| Treat every REMOVE as a crash | model maintenance as a drain | the trace does not distinguish them; overstates failure cost |
| Compress time by F, keep real heartbeat settings | scale heartbeats down | keeps the real-system settings meaningful; makes trace-time recovery F times slower, reported as such |

### 5.4 What I would change at 10x

At 10x the machines (the whole ~12,500-machine cell) and 10x the job rate:

* **Placement cost.** Every placement scans all machines (O(M)). Index machines by free capacity
  (bucketed by dominant share, or a tree keyed on free CPU/memory) so a placement is O(log M).
* **Queueing.** Backfill exists (section 6) but scans the whole queue each pass; bound it
  (`--backfill-depth`) or index pending jobs by size. Then priority queues; the trace's priority
  column is already parsed.
* **The global lock and fsync.** Group-commit the WAL (one fsync for many records, acknowledged
  after the fsync, outside the lock), then shard state by machine pool so detectors and schedulers
  do not contend on one mutex.
* **Durability and availability.** Replace the single WAL with a replicated log (Raft); the
  `Journal` interface is the seam. Add snapshots and log truncation so restart time stops growing
  with history.
* **Dispatch latency.** Stream assignments to workers instead of piggybacking on 1 s heartbeats.
* **Failure handling.** Distinguish drains from crashes (no rerun needed for a drained machine);
  adapt detection timeouts to observed heartbeat jitter; rate-limit mass rescheduling when many
  machines disappear at once.
* **Evaluation.** Replay longer windows (and keep long-running tasks with a censored runtime) so the
  workload is not limited to short tasks; add a stranded-capacity metric to test the hypothesis in
  section 3.4.

## 6. Scheduler improvements after the placement result

Section 3 showed that the choice of machine barely matters on this trace (a few percent between
policies) while strict FIFO's head-of-line blocking dominates waiting: in the heaviest window the
median task waited about half an hour behind a head that fit nowhere. So the next change targets
the queue, not the placement. Measured effects: BENCHMARKS.md section 3.

### 6.1 Backfill (`SchedulerOptions::backfill`)

Every pass still places jobs from the head until the head fits nowhere. Then:

* **none** (default): stop. Strict FIFO, as before; all earlier results use it.
* **greedy**: try every job behind the head, in queue order, and place each one that fits. A
  large head can starve: small jobs keep taking the capacity it is waiting for. Kept as a
  reference point.
* **reserve**: the head gets a reservation on one machine, the ALIVE machine big enough for it
  with the smallest *shortfall* (the larger of its per-resource missing capacity, as a fraction of
  the machine's capacity). Jobs behind the head may go anywhere except that machine.

Why reserve is starvation-free without runtime estimates: the reserved machine gets no new work,
so its shortfall can only fall as its jobs finish; the reservation moves only to a machine with a
strictly smaller shortfall. Every job has a finite runtime, so the minimum shortfall reaches 0 and
the head runs. (If no live machine is big enough for the head, nothing is reserved; the head
cannot run anyway until one joins.) What it does *not* guarantee: that the head starts as early
as under FIFO. FIFO lets every machine drain towards the head; reserve drains only one, and the
others are kept busy by backfilled jobs. That is the measured cost (worst-case wait up).

Why not EASY backfill (reserve a *start time* for the head and backfill only jobs that finish
before it): it needs runtime estimates. The replay knows exact runtimes, so EASY here would be an
oracle that no real scheduler has; user-supplied estimates are notoriously poor. Not implemented.

Cost per pass: O(queue length) cheap size checks (a job larger than the largest free capacity of
either resource is skipped without asking the policy), plus O(machines) per candidate that might
fit. `--backfill-depth N` bounds the scan; the benchmarks use the whole queue.

### 6.2 Heartbeat-freshness filter (`SchedulerOptions::fresh_heartbeat`)

Section 4 measured 17-41 attempts per run placed on a machine that had already died but was not
yet SUSPECT (silent < 3 s). With the filter on, a machine is a candidate only if its last
heartbeat is newer than `now - fresh_heartbeat` (1.5 s for 1 s heartbeats). A healthy machine is
skipped at most until its next heartbeat; a dead one never heartbeats again.

There is deliberately no fallback to stale machines when no fresh machine fits: on a busy cluster
the stale machine with free room is precisely the one that died (its work stopped finishing, but
the allocation stays until DEAD), so a fallback would place the work there anyway.

It cannot catch everything: a machine that dies just after a heartbeat looks fresh for up to
1.5 s. And the replay's heartbeats are perfectly periodic, so it cannot measure the cost of
skipping healthy-but-late workers in a real network; a production setting must exceed the
heartbeat interval plus its observed jitter.

### 6.3 Where it lives

Both are `Scheduler` options, so the live control plane (`csched_control --backfill reserve
--fresh-heartbeat-ms 1500`) and the replay (`trace_bench --backfill ... --fresh-heartbeat-ms ...`)
run the same code. Policies see a `PlacementFilter` (minimum heartbeat time, excluded machine)
and never know whether they are placing a head or a backfilled job.
