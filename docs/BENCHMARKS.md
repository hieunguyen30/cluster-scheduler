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
