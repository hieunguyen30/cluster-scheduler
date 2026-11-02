# Benchmarks

Measured numbers only. Anything not yet run is marked TODO. Raw outputs are in `results/`.

## Setup

* **Input:** Google ClusterData2011_2 trace, windows A (task_events part 1), B (part 4),
  C (part 7); see `docs/DESIGN.md` section 1 for what is kept and why.
* **Engine:** the trace replay simulator (`trace_bench`), which drives the production
  `ClusterState` / `Scheduler` / placement policies on a virtual clock. It is deterministic: the same
  inputs give identical results.
* **Host:** WSL2 Ubuntu 24.04 on Windows 11, 14 logical CPUs, GCC 13.3, RelWithDebInfo build. The
  host only affects how long a replay takes (about 0.1 s per run), not the results.
* **Fixed settings:** time compression 60 (only matters for failure detection), failures off for
  placement results, machine-sample seeds 1-5.

## Reproduce

```bash
# trace files in data/ (see README for download)
scripts/build.sh plain
scripts/exp_trace_placement.sh     # -> results/trace_placement.{txt,md}
scripts/exp_trace_sensitivity.sh   # -> results/trace_sensitivity.{txt,md}
scripts/trace_sweep.sh             # utilization / wait vs machine count (first-fit)
```

## Placement benchmark on the real trace

**Machines.** For each (window, seed), M is the largest machine count at which **first-fit**
reaches 70% in-window utilization of the bottleneck resource (`docs/DESIGN.md` section 3). The
sample always contains every machine REMOVEd in the window. Resources are normalized: 1.0 = the
largest machine in the trace for that resource. Sample composition for seed 1 (normalized
CPU, memory: count):

| Window | Jobs replayed | M (seeds 1-5) | Sample mix, seed 1 |
|---|---|---|---|
| A | 13,891 | 96, 82, 98, 103, 100 | (0.25, 0.25): 1, (0.5, 0.12): 2, (0.5, 0.25): 33, (0.5, 0.50): 46, (0.5, 0.75): 5, (1, 1): 9 |
| B | 21,305 | 114, 107, 110, 106, 101 | (0.25, 0.25): 1, (0.5, 0.12): 1, (0.5, 0.25): 34, (0.5, 0.50): 64, (0.5, 0.75): 7, (1, 1): 7 |
| C | 12,570 | 185, 185, 181, 176, 179 | (0.25, 0.25): 5, (0.5, 0.25): 57, (0.5, 0.50): 95, (0.5, 0.75): 20, (1, 1): 8 |

**Results** (mean over 5 seeds, min..max in parentheses; queue wait = submit to first placement,
in trace seconds; utilization = time-averaged allocation / capacity over the 83.5-minute window):

### Window A (M about 96)

| policy | wait p50 (s) | wait p95 (s) | CPU util | memory util |
|---|---|---|---|---|
| best-fit | 1818 (1591..2623) | 15681 (14234..19940) | 0.695 (0.688..0.712) | 0.553 (0.516..0.598) |
| first-fit | 1837 (1589..2803) | 15614 (14152..19994) | 0.702 (0.701..0.703) | 0.555 (0.521..0.589) |
| least-loaded | 1823 (1579..2776) | 15638 (14167..20097) | 0.710 (0.707..0.713) | 0.560 (0.526..0.593) |
| round-robin | 1802 (1575..2670) | 15568 (14119..19926) | 0.714 (0.710..0.721) | 0.563 (0.527..0.606) |

Every baseline beat best-fit on each metric in 4 or 5 of the 5 seeds: by about 1% on waits and
1-2 points on utilization.

### Window B (M about 108)

| policy | wait p50 (s) | wait p95 (s) | CPU util | memory util |
|---|---|---|---|---|
| best-fit | 815 (738..1035) | 1409 (1343..1600) | 0.670 (0.659..0.685) | 0.679 (0.666..0.689) |
| first-fit | 701 (633..876) | 1318 (1246..1503) | 0.690 (0.673..0.703) | 0.698 (0.688..0.703) |
| least-loaded | 690 (627..840) | 1307 (1244..1468) | 0.693 (0.675..0.709) | 0.701 (0.691..0.705) |
| round-robin | 680 (624..806) | 1301 (1240..1448) | 0.694 (0.676..0.711) | 0.702 (0.691..0.708) |

**Best-fit was the worst policy in all 5 seeds on every metric**: about 20% higher median wait than
round-robin and 2 points lower utilization.

### Window C (M about 181)

| policy | wait p50 (s) | wait p95 (s) | CPU util | memory util |
|---|---|---|---|---|
| best-fit | 0 | 615 (599..636) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |
| first-fit | 0 | 660 (649..690) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |
| least-loaded | 0 | 635 (614..646) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |
| round-robin | 0 | 675 (656..687) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) |

Best-fit had the lowest p95 wait in all 5 seeds (3-9% lower). Utilization is the same for every
policy: in C the load is arrival-limited at this M.

### Does the ranking depend on load? (fixed M, lighter than above, 5 seeds)

| Window, M | Lowest wait p95 | best-fit wait p95 vs best baseline |
|---|---|---|
| A, 150 | first-fit (8965 s) | 9179 s, worst |
| A, 300 | first-fit (2004 s) | 2495 s, worst |
| B, 150 | least-loaded (573 s) | 659 s, worst; median 141 s vs 63 s |
| B, 200 | round-robin (164 s) | 168 s, within noise |
| C, 220 | least-loaded (0 s) | 45 s |
| C, 300 | all equal (0 s) | equal |

Full tables: `results/trace_sensitivity.md`.

### What this does and does not show

* **Best-fit does not win on this trace.** It loses consistently in A and B, wins on tail wait only
  in C at one load, and loses in C at a lighter load. The differences are mostly small (a few
  percent) except B's median wait.
* The "HOL-blocked by fragmentation" metric was 1.000 for every policy whenever the queue was
  non-empty: with ~100 machines the head task always fits in the *aggregate* free capacity, so it
  cannot tell the policies apart at this scale.
* Waits in A and B are long (p95 of hours in A) because the calibrated point sits in the heavily
  loaded regime and the queue is strict FIFO with head-of-line blocking (DESIGN section 3).
* Single trace, three windows, only short tasks (DESIGN section 1.4), one random sample per seed;
  no confidence intervals are claimed with 5 seeds, only consistency counts.

## Failure recovery on real machine-removal events

TODO (Phase 3): jobs rerun, extra queue wait, wasted partial work, time to recover, exactly-once
completion check.
