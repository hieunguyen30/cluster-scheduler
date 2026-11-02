#!/usr/bin/env python3
"""Summarise results/trace_placement.txt (or trace_failures.txt) into markdown tables.

Per window: machine counts per seed, then per policy the mean (min..max over seeds) of queue wait
p50/p95 and in-window CPU/memory utilization, and how often best-fit was beaten on each metric
(paired by seed: same machine sample, same jobs).
"""
import re
import statistics as st
import sys
from collections import defaultdict

POLICIES = ["best-fit", "first-fit", "least-loaded", "round-robin"]
METRICS = [("wait_p50_s", "queue wait p50 (s)", False), ("wait_p95_s", "queue wait p95 (s)", False),
           ("cpu_util", "CPU util (window)", True), ("mem_util", "memory util (window)", True),
           ("frag_busy", "HOL-blocked by fragmentation (frac of busy time)", False)]


def fmt(vals, digits):
    m = st.mean(vals)
    if len(vals) == 1:
        return f"{m:.{digits}f}"
    return f"{m:.{digits}f} ({min(vals):.{digits}f}..{max(vals):.{digits}f})"


def main(path):
    res = defaultdict(lambda: defaultdict(dict))   # window -> policy -> seed -> kv
    meta = defaultdict(dict)                       # window -> seed -> machines line
    for line in open(path):
        m = re.match(r"seed=(\d+) (.*)", line.strip())
        if not m:
            continue
        seed, rest = m.group(1), m.group(2)
        if rest.startswith("RESULT"):
            kv = dict(re.findall(r"(\w+)=(\S+)", rest))
            res[kv["window"]][kv["policy"]][seed] = kv
        elif rest.startswith("# machines"):
            meta["_cur"]["machines"] = rest
        elif rest.startswith("# sample capacity"):
            meta["_cur"]["mix"] = rest
    for w in sorted(res):
        any_pol = next(iter(res[w].values()))
        seeds = sorted(any_pol, key=int)
        ms = [int(any_pol[s]["machines"]) for s in seeds]
        jobs = any_pol[seeds[0]]["jobs"]
        print(f"### Window {w}: {jobs} jobs, M = {', '.join(map(str, ms))} machines (seeds {', '.join(seeds)})\n")
        print("| policy | " + " | ".join(lbl for _, lbl, _ in METRICS) + " |")
        print("|---|" + "---|" * len(METRICS))
        for p in POLICIES:
            if p not in res[w]:
                continue
            cells = []
            for key, _, _ in METRICS:
                vals = [float(res[w][p][s][key]) for s in seeds]
                cells.append(fmt(vals, 0 if "wait" in key else 3))
            print(f"| {p} | " + " | ".join(cells) + " |")
        print()
        print("Seeds where each baseline beat best-fit (strictly better), out of", len(seeds), ":\n")
        print("| baseline | " + " | ".join(lbl for _, lbl, _ in METRICS) + " |")
        print("|---|" + "---|" * len(METRICS))
        for p in POLICIES[1:]:
            cells = []
            for key, _, higher in METRICS:
                wins = 0
                for s in seeds:
                    a, b = float(res[w][p][s][key]), float(res[w]["best-fit"][s][key])
                    wins += (a > b) if higher else (a < b)
                cells.append(str(wins))
            print(f"| {p} | " + " | ".join(cells) + " |")
        print()


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "results/trace_placement.txt")
