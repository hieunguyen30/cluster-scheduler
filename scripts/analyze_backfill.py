#!/usr/bin/env python3
"""Summarise results/trace_backfill.txt and results/trace_fresh.txt into markdown tables.

Backfill: per window, policy and backfill mode the mean (min..max over seeds) of queue wait
p50/p95/p99/max/mean and utilization, then the change against strict FIFO with the same policy
and seed (same machines, same jobs), with the number of seeds in which it improved.

Freshness: per window and backfill mode, summed over policies and seeds, the attempts placed on
dead machines, reruns, wasted work and the exactly-once counts, with the filter off and on.
"""
import re
import statistics as st
import sys
from collections import defaultdict

POLICIES = ["best-fit", "first-fit", "least-loaded", "round-robin"]
MODES = ["none", "reserve", "greedy"]
WAITS = [("wait_p50_s", "p50"), ("wait_p95_s", "p95"), ("wait_p99_s", "p99"),
         ("wait_max_s", "max"), ("wait_mean_s", "mean")]


def load(path):
    rows = []
    for line in open(path):
        m = re.match(r"seed=(\d+) (RESULT .*)", line.strip())
        if m:
            kv = dict(re.findall(r"(\w+)=(\S+)", m.group(2)))
            kv["seed"] = m.group(1)
            rows.append(kv)
    return rows


def fmt(vals, digits=0):
    m = st.mean(vals)
    if len(vals) == 1:
        return f"{m:.{digits}f}"
    return f"{m:.{digits}f} ({min(vals):.{digits}f}..{max(vals):.{digits}f})"


def pct(new, old):
    return float("nan") if old == 0 else 100.0 * (new - old) / old


def backfill(path):
    res = defaultdict(dict)  # (window, policy, mode) -> seed -> kv
    for kv in load(path):
        res[(kv["window"], kv["policy"], kv["backfill"])][kv["seed"]] = kv
    windows = sorted({k[0] for k in res})
    print("## Backfill (failures off)\n")
    for w in windows:
        seeds = sorted(res[(w, "first-fit", "none")], key=int)
        print(f"### Window {w} ({len(seeds)} seeds; waits in trace seconds)\n")
        print("| policy | backfill | wait p50 | wait p95 | wait p99 | wait max | wait mean "
              "| CPU util | memory util |")
        print("|---|---|---|---|---|---|---|---|---|")
        for p in POLICIES:
            for mode in MODES:
                r = res.get((w, p, mode))
                if not r:
                    continue
                cells = [fmt([float(r[s][k]) for s in seeds]) for k, _ in WAITS]
                cells += [fmt([float(r[s][k]) for s in seeds], 3) for k in ("cpu_util", "mem_util")]
                print(f"| {p} | {mode} | " + " | ".join(cells) + " |")
        print()
        print(f"Change against strict FIFO, same policy and seed: mean % change "
              f"[seeds improved / {len(seeds)}]\n")
        print("| policy | backfill | " + " | ".join(f"wait {lbl}" for _, lbl in WAITS)
              + " | CPU util (points) |")
        print("|---|---|" + "---|" * (len(WAITS) + 1))
        for p in POLICIES:
            base = res.get((w, p, "none"))
            for mode in MODES[1:]:
                r = res.get((w, p, mode))
                if not r or not base:
                    continue
                cells = []
                for k, _ in WAITS:
                    if all(float(base[s][k]) == 0 for s in seeds):
                        cells.append("n/a (0 in FIFO)")
                        continue
                    ch = [pct(float(r[s][k]), float(base[s][k])) for s in seeds]
                    better = sum(float(r[s][k]) < float(base[s][k]) for s in seeds)
                    cells.append(f"{st.mean(ch):+.0f}% [{better}]")
                du = [100 * (float(r[s]["cpu_util"]) - float(base[s]["cpu_util"])) for s in seeds]
                cells.append(f"{st.mean(du):+.1f}")
                print(f"| {p} | {mode} | " + " | ".join(cells) + " |")
        print()


def fresh(path):
    res = defaultdict(list)  # (window, mode, fresh) -> rows
    for kv in load(path):
        res[(kv["window"], kv["backfill"], kv["fresh_hb_ms"])].append(kv)
    windows = sorted({k[0] for k in res})
    print("## Heartbeat-freshness filter (failures on, real REMOVEs)\n")
    print("Sums over 4 policies x seeds per row; wait p95 is the mean over those runs.\n")
    print("| window | backfill | fresh filter | runs | placed on dead machine | lost attempts "
          "| jobs rerun | wasted task-hours | wait p95 (s) | jobs with one FINISH | with >1 "
          "| false DEAD |")
    print("|---|---|---|---|---|---|---|---|---|---|---|---|")
    total_jobs = total_one = total_multi = 0
    for w in windows:
        for mode in ("none", "reserve"):
            for f in ("0", "1500"):
                rows = res.get((w, mode, f), [])
                if not rows:
                    continue
                s = lambda k: sum(int(float(r[k])) for r in rows)
                jobs, one, multi = s("jobs"), s("jobs_one_finish"), s("jobs_multi_finish")
                total_jobs += jobs; total_one += one; total_multi += multi
                print(f"| {w} | {mode} | {'off' if f == '0' else f + ' ms'} | {len(rows)} "
                      f"| {s('on_dead_machine')} | {s('lost_attempts')} | {s('jobs_rerun')} "
                      f"| {sum(float(r['wasted_task_s']) for r in rows) / 3600:.1f} "
                      f"| {st.mean(float(r['wait_p95_s']) for r in rows):.0f} "
                      f"| {one} of {jobs} | {multi} | {s('false_dead')} |")
    print(f"\nExactly once, all freshness runs: {total_one} of {total_jobs} jobs committed exactly "
          f"one FINISH; {total_multi} committed more than one.")


if __name__ == "__main__":
    backfill(sys.argv[1] if len(sys.argv) > 1 else "results/trace_backfill.txt")
    print()
    fresh(sys.argv[2] if len(sys.argv) > 2 else "results/trace_fresh.txt")
