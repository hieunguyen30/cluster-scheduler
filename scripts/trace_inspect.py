#!/usr/bin/env python3
"""Inspect the local Google ClusterData2011_2 files in data/ (read-only, stdlib only).

Prints, per task_events part: row count, time range (excluding the special values 0 and
2^63-1), and counts per event type; for machine_events: counts per event type, machine count,
capacity distribution, and REMOVE events inside each analysis window.

Event-type codes are from the trace's format + schema document (v2.1, 2014-11-17):
  machine: ADD 0, REMOVE 1, UPDATE 2
  task:    SUBMIT 0, SCHEDULE 1, EVICT 2, FAIL 3, FINISH 4, KILL 5, LOST 6,
           UPDATE_PENDING 7, UPDATE_RUNNING 8
Usage: python3 scripts/trace_inspect.py [data_dir]
"""
import collections
import csv
import gzip
import os
import sys

MAXINT = 2**63 - 1
TASK_TYPES = ["SUBMIT", "SCHEDULE", "EVICT", "FAIL", "FINISH", "KILL", "LOST",
              "UPDATE_PENDING", "UPDATE_RUNNING"]
MACHINE_TYPES = ["ADD", "REMOVE", "UPDATE"]
WINDOWS = {"A": (1, 2), "B": (4, 5), "C": (7, 8)}  # (window part, follow-up part)


def rows(path):
    with gzip.open(path, "rt", newline="") as f:
        yield from csv.reader(f)


def task_part(data, n):
    return os.path.join(data, "task_events", f"part-{n:05d}-of-00500.csv.gz")


def main():
    data = sys.argv[1] if len(sys.argv) > 1 else "data"
    ranges = {}
    print("== task_events parts")
    for n in range(10):
        p = task_part(data, n)
        if not os.path.exists(p):
            continue
        cnt = collections.Counter()
        tmin, tmax, total, zero, maxint = None, None, 0, 0, 0
        for r in rows(p):
            total += 1
            t = int(r[0])
            cnt[int(r[5])] += 1
            if t == 0:
                zero += 1
                continue
            if t == MAXINT:
                maxint += 1
                continue
            tmin = t if tmin is None else min(tmin, t)
            tmax = t if tmax is None else max(tmax, t)
        ranges[n] = (tmin, tmax)
        types = " ".join(f"{TASK_TYPES[k]}={v}" for k, v in sorted(cnt.items()))
        print(f"part {n}: rows={total} time0={zero} maxint={maxint} "
              f"range=[{tmin/1e6 if tmin else None:.1f}s, {tmax/1e6 if tmax else None:.1f}s] {types}")

    print("== machine_events")
    mcnt = collections.Counter()
    caps = collections.Counter()
    machines = set()
    removes = []
    for r in rows(os.path.join(data, "machine_events", "part-00000-of-00001.csv.gz")):
        t, mid, et = int(r[0]), int(r[1]), int(r[2])
        mcnt[et] += 1
        machines.add(mid)
        if et == 0 and r[4] and r[5]:
            caps[(r[4], r[5])] += 1
        if et == 1:
            removes.append((t, mid))
    print("events:", " ".join(f"{MACHINE_TYPES[k]}={v}" for k, v in sorted(mcnt.items())),
          f"distinct machines={len(machines)}")
    print("ADD capacities (cpu, mem) -> count, top 10:")
    for (c, m), v in caps.most_common(10):
        print(f"   cpu={c} mem={m}: {v}")
    print("== REMOVE events inside each window (window = time range of its task_events part)")
    for name, (wp, fp) in WINDOWS.items():
        if wp not in ranges:
            continue
        lo, hi = ranges[wp]
        inside = [x for x in removes if lo <= x[0] <= hi]
        print(f"window {name}: part {wp} [{lo/1e6:.1f}s, {hi/1e6:.1f}s] "
              f"({(hi-lo)/1e6/60:.1f} min) REMOVE events={len(inside)} "
              f"distinct machines={len({m for _, m in inside})}")


if __name__ == "__main__":
    main()
