#!/usr/bin/env python3
"""Exactly-once totals over every failures-on run in results/trace_failures.txt."""
import re
import sys

runs = jobs = one = multi = completed = 0
for line in open(sys.argv[1] if len(sys.argv) > 1 else "results/trace_failures.txt"):
    if "RESULT" not in line or "failures=on" not in line:
        continue
    kv = dict(re.findall(r"(\w+)=(\S+)", line))
    runs += 1
    jobs += int(kv["jobs"])
    completed += int(kv["completed"])
    one += int(kv["jobs_one_finish"])
    multi += int(kv["jobs_multi_finish"])
print(f"runs={runs} jobs={jobs} completed={completed} exactly_one_finish={one} more_than_one={multi}")
