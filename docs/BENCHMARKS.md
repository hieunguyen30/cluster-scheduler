# Benchmarks

Measured numbers only. Raw outputs are in `results/`; every table here is generated from them by
the scripts named below.

## Setup

* **Input:** Google ClusterData2011_2 trace, windows A (task_events part 1), B (part 4),
  C (part 7), each 83.5 minutes of submissions; see `docs/DESIGN.md` section 1 for what is kept.
* **Engine:** the trace replay simulator (`trace_bench`), which drives the production
  `ClusterState` / `Scheduler` / placement policies on a virtual clock. It is deterministic: the same
  inputs give identical results.
* **Host:** WSL2 Ubuntu 24.04 on Windows 11, 14 logical CPUs, GCC 13.3, RelWithDebInfo build. The
  host only affects how long a replay takes (about 0.1-1 s per run), not the results.
* **Fixed settings:** time compression 60; machine-sample seeds 1-5; placement results with
  failures off; failure results with heartbeat 1 s, SUSPECT 3 s, DEAD 5 s, detector every 250 ms
  (replay time).

## Reproduce

```bash
# trace files in data/ (see README for the download)
scripts/build.sh plain
scripts/exp_trace_placement.sh     # -> results/trace_placement.{txt,md}
scripts/exp_trace_sensitivity.sh   # -> results/trace_sensitivity.{txt,md}
scripts/exp_trace_failures.sh      # -> results/trace_failures{,_compression}.txt, trace_failures.md
scripts/exp_trace_backfill.sh      # -> results/trace_backfill.txt, trace_fresh.txt, trace_backfill.md
scripts/trace_sweep.sh             # utilization / wait vs machine count (first-fit)
```

## 1. Placement on the real trace

**Machines.** For each (window, seed), M is the largest machine count at which **first-fit**
reaches 70% in-window utilization of the bottleneck resource (`docs/DESIGN.md` section 3). The
sample always contains every machine REMOVEd in the window, registered in random order.
Resources are normalized: 1.0 = the largest machine in the trace for that resource. Sample
composition for seed 1 (normalized CPU, memory: count):

| Window | Jobs replayed | M (seeds 1-5) | Sample mix, seed 1 |
|---|---|---|---|
| A | 13,891 | 94, 80, 101, 102, 98 | (0.25, 0.25): 1, (0.5, 0.12): 2, (0.5, 0.25): 33, (0.5, 0.50): 45, (0.5, 0.75): 5, (1, 1): 8 |
| B | 21,305 | 79, 108, 109, 106, 107 | (0.25, 0.25): 1, (0.5, 0.25): 24, (0.5, 0.50): 44, (0.5, 0.75): 6, (1, 1): 4 |
| C | 12,570 | 185, 185, 181, 176, 179 | (0.25, 0.25): 5, (0.5, 0.25): 57, (0.5, 0.50): 95, (0.5, 0.75): 20, (1, 1): 8 |

Results are the mean over 5 seeds, with min..max in parentheses. Queue wait is submit to first
placement, in trace seconds. Utilization is time-averaged allocation / capacity over the
83.5-minute window.

### Window A

| policy | wait p50 (s) | wait p95 (s) | CPU util | memory util |
|---|---|---|---|---|
| best-fit | 1987 (1590..3340) | 15939 (13947..20363) | 0.697 (0.689..0.707) | 0.554 (0.510..0.593) |
| first-fit | 1867 (1574..2901) | 15904 (13870..20403) | 0.705 (0.702..0.707) | 0.559 (0.516..0.589) |
| least-loaded | 1885 (1567..3040) | 15890 (13878..20331) | 0.710 (0.708..0.714) | 0.562 (0.519..0.595) |
| round-robin | 1872 (1567..2986) | 15855 (13844..20379) | 0.713 (0.710..0.716) | 0.563 (0.520..0.595) |

Every baseline beat best-fit on each metric in 4 or 5 of the 5 seeds: by about 6% on median wait,
under 1% on p95 wait, and 1-2 points on utilization.

### Window B

| policy | wait p50 (s) | wait p95 (s) | CPU util | memory util |
|---|---|---|---|---|
| best-fit | 1098 (763..2362) | 1668 (1358..2824) | 0.672 (0.664..0.685) | 0.680 (0.671..0.687) |
| first-fit | 972 (660..2172) | 1552 (1268..2612) | 0.694 (0.685..0.702) | 0.699 (0.684..0.708) |
| least-loaded | 949 (656..2083) | 1531 (1267..2540) | 0.698 (0.689..0.706) | 0.704 (0.687..0.724) |
| round-robin | 943 (644..2076) | 1525 (1260..2534) | 0.698 (0.689..0.707) | 0.704 (0.686..0.725) |

**Best-fit was the worst policy in all 5 seeds on every metric**: about 16% higher median wait and
9% higher p95 wait than round-robin, and about 2.5 points lower utilization.

### Window C

| policy | wait p50 (s) | wait p95 (s) | CPU util | memory util |
|---|---|---|---|---|
| best-fit | 0 | 615 (599..636) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |
| first-fit | 0 | 657 (640..678) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |
| least-loaded | 0 | 637 (613..650) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |
| round-robin | 0 | 698 (663..774) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |

Best-fit had the lowest p95 wait in 4 or 5 of 5 seeds against every baseline (3-12% lower).
Utilization is the same for every policy: in C the load is arrival-limited at this M.

### Does the ranking depend on load? (fixed, lighter M; 5 seeds)

| Window, M | Lowest wait p95 | best-fit wait p95 |
|---|---|---|
| A, 150 | first-fit, 8937 s | 9179 s, worst |
| A, 300 | first-fit, 2016 s | 2495 s, worst |
| B, 150 | round-robin, 572 s | 659 s, worst (median 141 s vs least-loaded 63 s) |
| B, 200 | round-robin, 167 s | 168 s, tied (first-fit worst at 205 s) |
| C, 220 | least-loaded, 0 s | 45 s |
| C, 300 | all policies 0 s | 0 s |

Full tables: `results/trace_sensitivity.md`.

### What this shows and does not show

* **Best-fit does not win on this trace.** It loses consistently in A and B, wins on tail wait only
  in C at the calibrated load, and loses in C at a lighter load. Most differences are a few
  percent; the largest is B's median wait.
* The "HOL-blocked by fragmentation" metric was 1.000 for every policy whenever the queue was
  non-empty: with ~100 machines the head task always fits in the *aggregate* free capacity, so the
  metric cannot separate the policies at this scale.
* Waits in A and B are long (p95 of hours in A) because the calibrated point is heavily loaded and
  the queue is strict FIFO with head-of-line blocking (DESIGN section 3.2).
* Single trace, three windows, short tasks only (DESIGN section 1.4); 5 random samples per window,
  so only consistency counts are claimed, no confidence intervals.

## 2. Failure recovery on real machine-removal events

Every REMOVE event of a sampled machine in the window is replayed: the machine stops
heartbeating and its running attempts die; the detector declares it DEAD, its jobs are requeued;
a later ADD re-registers it (DESIGN section 4). The sample contains all removed machines, so the
failure rate is 70-160 times the real cluster's (DESIGN section 3.3). Same M and seeds as above.

### Best-fit (mean, min..max over 5 seeds)

| | A | B | C |
|---|---|---|---|
| REMOVE events applied / machines re-added | 14 / 9 | 13 / 9 | 19 / 16 |
| machines declared DEAD (others came back first) | 13 | 12 (12..13) | 17 (16..17) |
| running attempts killed | 130 (105..170) | 219 (200..240) | 238 (214..262) |
| attempts placed on a dead, not-yet-detected machine | 20 (6..31) | 17 (0..24) | 41 (32..46) |
| jobs rerun | 141 (118..194) | 229 (216..259) | 272 (246..290) |
| wasted partial work, task-hours | 15.5 (14.4..17.0) | 21.8 (18.4..24.8) | 42.5 (31.0..54.7) |
| wasted partial work, normalized CPU-hours | 0.73 (0.64..0.92) | 0.59 (0.45..0.72) | 1.14 (0.93..1.42) |
| extra queue wait of reruns (requeue to placement), task-hours | 1.3 (0.3..2.1) | 0.8 (0.1..2.2) | 0.0 (0.0..0.1) |
| detection, removal to DEAD (replay s) | 4.64 (max 5.17) | 4.71 (max 5.16) | 4.63 (max 5.17) |
| recovery, work lost to running again (replay s): mean / max | 5.07 / 10.14 | 4.87 / 8.05 | 4.36 / 6.47 |
| jobs with exactly one committed FINISH | 69,455 of 69,455 | 106,525 of 106,525 | 62,850 of 62,850 |
| jobs with more than one FINISH | 0 | 0 | 0 |

(The FINISH counts add up 5 seeds: e.g. 5 x 13,891 = 69,455 in A.)

**Exactly once:** across all 60 failure runs (3 windows x 4 policies x 5 seeds), 955,320 of
955,320 job completions were committed exactly once (`scripts/count_finishes.py`): no job committed
more than one FINISH, and nothing was declared DEAD that had not been removed. Every rerun was
deduplicated by the assignment generation: completions from killed attempts were dropped.

**Recovery time is set by the heartbeat settings.** Detection averaged 4.6-4.7 s of replay time
for a 5 s DEAD threshold and 1 s heartbeat (the last heartbeat before a removal is up to 1 s old),
and recovery adds little on top because spare capacity was usually available. In trace time these
are multiplied by the compression factor:

| Window | compression F | detection mean (replay s) | detection mean (trace s) | recovery mean (trace s) |
|---|---|---|---|---|
| A | 1 | 4.67 | 5 | 26 |
| A | 10 | 4.70 | 47 | 62 |
| A | 60 | 4.69 | 281 | 294 |
| B | 1 | 4.61 | 5 | 24 |
| B | 60 | 4.65 | 279 | 320 |
| C | 1 | 4.65 | 5 | 5 |
| C | 60 | 4.64 | 278 | 262 |

(best-fit, seed 1; all rows in `results/trace_failures.md`)

### Effect on queue wait, all policies (p95, failures off -> on, mean over seeds)

| Window | best-fit | first-fit | least-loaded | round-robin |
|---|---|---|---|---|
| A | 15939 -> 17590 s (+10%) | 15904 -> 17522 s (+10%) | 15890 -> 17550 s (+10%) | 15855 -> 17545 s (+11%) |
| B | 1668 -> 1854 s (+11%) | 1552 -> 1738 s (+12%) | 1531 -> 1705 s (+11%) | 1525 -> 1700 s (+12%) |
| C | 615 -> 645 s (+5%) | 657 -> 667 s (+2%) | 637 -> 682 s (+7%) | 698 -> 800 s (+15%) |

The reruns' own extra queue wait is small (above), so most of this increase is presumably the
capacity that is missing while removed machines are down. That split is an inference; it was not
measured separately.

### Wasted work by policy (mean over seeds)

| Window | best-fit | first-fit | least-loaded | round-robin |
|---|---|---|---|---|
| A: jobs rerun / task-hours wasted | 141 / 15.5 | 136 / 23.9 | 131 / 17.8 | 131 / 17.2 |
| B | 229 / 21.8 | 239 / 24.7 | 234 / 29.0 | 234 / 28.3 |
| C | 272 / 42.5 | 236 / 43.6 | 231 / 45.5 | 250 / 48.5 |

No policy is consistently better at avoiding wasted work; placement is blind to which machines
will fail.

### What this does not show

* REMOVE is treated as a crash; the trace does not say which removals were planned maintenance.
* The replay drives the real failure logic (`ClusterState`: heartbeats, SUSPECT/DEAD, LOST,
  requeue, re-registration, generation fencing) but not the network, gRPC or the WAL's disk I/O;
  those were measured separately on real processes earlier in the project.
* Recovery assumes the replacement machine is immediately available; there is no image pull,
  start-up time or data locality in the model.

## 3. Backfill and the heartbeat-freshness filter

Same windows, seeds, machine samples and M as sections 1 and 2 (M is calibrated with strict FIFO
first-fit in every run). Mechanisms: `docs/DESIGN.md` section 6. Full tables, including every
policy x mode with min..max: `results/trace_backfill.md`.

### Backfill, failures off

Change against strict FIFO **with the same policy and seed** (same machines, same jobs), mean
over 5 seeds; the range is across the four policies. `reserve` = backfill with a one-machine
reservation for the blocked head (no runtime estimates); `greedy` = backfill without one.

| Window | mode | wait p50 | wait p95 | wait p99 | wait mean | **wait max** | CPU util |
|---|---|---|---|---|---|---|---|
| A | reserve | -78..-81% | -17..-18% | -3% | -63..-64% | **+6%** | +4.0..+5.0 points |
| A | greedy | -79..-82% | -18% | -3% | -63..-64% | **+6%** | +3.9..+5.1 points |
| B | reserve | -83..-87% | -6..-25% | +2..-13% | -53..-58% | **+22..+39%** | +3.8..+4.6 points |
| B | greedy | -84..-87% | -4..-23% | +3..-12% | -53..-59% | **+43..+67%** | +3.7..+4.5 points |
| C | reserve | 0 s in both | -77..-80% | -31..-41% | -54..-62% | **-3..+6%** | within 0.1 point |
| C | greedy | 0 s in both | -77..-80% | -32..-42% | -55..-63% | **-3..+4%** | within 0.1 point |

Consistency: median and mean wait improved in 5 of 5 seeds for every policy in every window
where they were non-zero; p95 improved in 5 of 5 seeds except best-fit in B (4 of 5). The
maximum wait got **worse** in every seed in A and B.

Absolute values (mean over seeds, trace seconds), FIFO -> reserve:

| Window | policy | wait p50 | wait p95 | wait max |
|---|---|---|---|---|
| A | first-fit | 1867 -> 403 | 15904 -> 13103 | 16157 -> 17077 |
| A | round-robin | 1872 -> 406 | 15855 -> 13105 | 16109 -> 17049 |
| B | first-fit | 972 -> 178 | 1552 -> 1299 | 1681 -> 2090 |
| B | round-robin | 943 -> 137 | 1525 -> 1196 | 1652 -> 2197 |
| C | best-fit | 0 -> 0 | 615 -> 123 | 1271 -> 1346 |
| C | round-robin | 0 -> 0 | 698 -> 155 | 1372 -> 1372 |

What this shows:

* **Head-of-line blocking, not placement, was the bottleneck.** Backfill moved median wait by
  about 80%; switching placement policy under FIFO moved it by a few percent (section 1).
* **The cost is the worst case.** Jobs that are large relative to free capacity wait longer: in
  B the longest wait grew by a fifth to two fifths with the reservation, and by up to two thirds
  without it. The reservation roughly halves that cost relative to greedy in B. In A and C greedy has a
  slightly lower median (up to 12% lower, round-robin in A) and the same p95 and maximum to
  within a few percent.
* **Utilization rose 4-5 points in A and B** (the queue was non-empty, so idle capacity could now
  be used). In C the load is arrival-limited, so utilization cannot rise.
* **Policy ranking under backfill** is still within a few percent; best-fit gains least in B on
  p95 (-6% vs -19..-25% for the others).
* Not measured: EASY backfill (needs runtime estimates, DESIGN 6.1); the cost of a longer
  backfill scan on the live control plane (the replay does not time passes).

### Fixing the tail: age-based escalation (`escalate_after`)

Why the maximum got worse was measured, not assumed. A new metric, the longest any one head sat
blocked, showed that `reserve` already protects the head: about 2 minutes at most in window B
(seed 1: 116 s with the reservation, 1544 s without it). So the tail is not a head stuck behind
small jobs. It is large jobs queued *behind* other large heads: each large head drains only its
one reserved machine, so a run of them is served slowly and the jobs behind them age before they
ever reach the head. A first attempt (stop backfilling once a head had been blocked for T) never
fired, for that reason.

The fix keys on the head's age instead: while the blocked head has waited at least T since
submission, no backfill, so every machine drains toward it as under FIFO. The head is the oldest
pending job, so this bounds every job's wait. No runtime estimates (DECISIONS D53).

Same windows, seeds and M as above; 4 policies x 5 seeds = 20 runs per row; change against FIFO
with the same policy and seed, [runs improved / 20]. Full table: `results/trace_escalate.md`.

| Window | config | wait p50 | wait p95 | wait p99 | **wait max** | wait mean |
|---|---|---|---|---|---|---|
| A | reserve | -79% [20] | -18% [20] | -3% [19] | **+6% [0]** | -63% [20] |
| A | reserve, T=1200 s | -61% [20] | +0% [8] | -0% [9] | **+0% [9]** | -23% [20] |
| A | reserve, T=2400 s | -79% [20] | +0% [8] | -0% [9] | **+2% [8]** | -48% [20] |
| B | reserve | -85% [20] | -18% [19] | -6% [16] | **+30% [0]** | -56% [20] |
| B | reserve, T=1200 s | -70% [20] | -19% [20] | -12% [20] | **-7% [20]** | -47% [20] |
| B | reserve, T=2400 s | -84% [20] | -19% [20] | -9% [19] | **+25% [2]** | -55% [20] |
| C | reserve | 0 s in both | -79% [20] | -35% [20] | **+1% [7]** | -58% [20] |
| C | reserve, T=1200 s | 0 s in both | -79% [20] | -35% [20] | **-1% [14]** | -57% [20] |

* **Window B, T = 1200 s: better than FIFO on every percentile, worst case included, in 20 of
  20 runs**, while keeping most of the median gain (-70% instead of -85%). Plain `reserve` made
  the maximum worse in all 20.
* **T is a dial, not a free win.** In A (heavily overloaded; FIFO p95 is ~4.4 hours) the backlog
  is always older than T, so escalation is on most of the time: it removes the +6% maximum but
  also gives back the p95 gain. At T = 600 s, A and B collapse to roughly FIFO (median -1% and
  -4%). In C the load is light and T >= 1200 s rarely fires.
* The threshold is in trace seconds; the right T depends on the workload's job lengths and load,
  so in production it would be a tuned SLO-style setting, not a constant.

### Heartbeat-freshness filter, failures on (real REMOVEs)

Sum over 4 policies x 5 seeds = 20 runs per row; filter = place only on machines that
heartbeated within the last 1.5 s (heartbeat every 1 s).

| Window | backfill | filter | attempts placed on a dead machine | lost attempts | wasted task-hours | wait p95 (s, mean) |
|---|---|---|---|---|---|---|
| A | none | off -> on | 380 -> 280 (-26%) | 2933 -> 2808 (-4%) | 372 -> 374 | 17552 -> 17554 |
| B | none | off -> on | 207 -> 104 (-50%) | 4776 -> 4621 (-3%) | 519 -> 519 | 1749 -> 1749 |
| C | none | off -> on | 716 -> 291 (-59%) | 5097 -> 4700 (-8%) | 901 -> 899 | 699 -> 697 |
| A | reserve | off -> on | 386 -> 292 (-24%) | 3731 -> 3697 (-1%) | 481 -> 488 | 14126 -> 14119 |
| B | reserve | off -> on | 138 -> 78 (-43%) | 5264 -> 5180 (-2%) | 627 -> 630 | 1562 -> 1559 |
| C | reserve | off -> on | 722 -> 271 (-62%) | 4988 -> 4528 (-9%) | 877 -> 874 | 162 -> 162 |

* The filter removes a quarter to three fifths of the placements on dead machines, not all: a
  machine that dies just after a heartbeat still looks fresh for up to 1.5 s.
* It barely changes wasted work or wait: wasted work comes from attempts that were *running* when
  their machine died, which no placement rule can prevent, and a placement on a dead machine
  wastes no work (it never started), only the few seconds until detection.
* The replay's heartbeats are perfectly periodic, so the cost of skipping healthy but late workers
  on a real network is not measured.
* Backfill raises the failure cost in A and B (more lost attempts and about 20-30% more wasted
  task-hours): more work is running when a machine dies.

**Exactly once:** across all 240 runs in this table (3 windows x 4 policies x 5 seeds x 2 backfill
modes x filter off/on), 3,821,280 of 3,821,280 job completions were committed exactly once; 0 jobs
committed more than one FINISH, 0 machines were declared DEAD without having been removed.
