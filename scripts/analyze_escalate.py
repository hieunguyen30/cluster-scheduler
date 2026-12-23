#!/usr/bin/env python3
"""Summarise results/trace_escalate.txt: RESERVE backfill with age-based escalation.

Per window and escalation limit T (0 = never), averaged over policies and seeds: queue wait
p50/p95/p99/max/mean, the longest any one head sat blocked, and the change against strict FIFO
with the same policy and seed (same machines, same jobs), with how many of the runs improved.
"""
import re
import statistics as st
import sys
from collections import defaultdict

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


def pct(new, old):
    return None if old == 0 else 100.0 * (new - old) / old


def main(path):
    runs = defaultdict(dict)  # (window, config) -> (policy, seed) -> kv
    for kv in load(path):
        cfg = "FIFO" if kv["backfill"] == "none" else f"reserve T={kv['escalate_s']}"
        runs[(kv["window"], cfg)][(kv["policy"], kv["seed"])] = kv
    windows = sorted({w for w, _ in runs})
    cfgs = sorted({c for _, c in runs},
                  key=lambda c: (-1 if c == "FIFO" else
                                 float("inf") if c == "reserve T=0" else float(c.split("=")[1])))
    print("## RESERVE backfill with age-based escalation (failures off)\n")
    print("T = escalate-after in trace seconds: while the blocked head has waited at least T "
          "since submission, no backfill. T=0: never (plain RESERVE). Means over 4 policies x "
          "seeds; waits in trace seconds.\n")
    for w in windows:
        base = runs[(w, "FIFO")]
        n = len(base)
        print(f"### Window {w} ({n} runs)\n")
        print("| config | " + " | ".join(f"wait {l}" for _, l in WAITS)
              + " | longest head block | vs FIFO: " + " | vs FIFO: ".join(l for _, l in WAITS)
              + " |")
        print("|---|" + "---|" * (2 * len(WAITS) + 1))
        for c in cfgs:
            r = runs.get((w, c))
            if not r:
                continue
            keys = sorted(r)
            cells = [f"{st.mean(float(r[k][m]) for k in keys):.0f}" for m, _ in WAITS]
            cells.append(f"{st.mean(float(r[k]['head_blocked_max_s']) for k in keys):.0f}")
            for m, _ in WAITS:
                if c == "FIFO":
                    cells.append("")
                    continue
                ch = [pct(float(r[k][m]), float(base[k][m])) for k in keys]
                ch = [x for x in ch if x is not None]
                if not ch:
                    cells.append("n/a")
                    continue
                better = sum(float(r[k][m]) < float(base[k][m]) for k in keys)
                cells.append(f"{st.mean(ch):+.0f}% [{better}/{len(keys)}]")
            print(f"| {c} | " + " | ".join(cells) + " |")
        print()


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "results/trace_escalate.txt")
