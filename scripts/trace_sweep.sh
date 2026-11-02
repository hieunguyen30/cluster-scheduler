#!/usr/bin/env bash
# Utilization / queue-wait curve as a function of the machine count M (first-fit, failures off).
# Used to choose M; see docs/DESIGN.md section 3. Usage: scripts/trace_sweep.sh [window ...]
cd "$(dirname "$0")/.."
BIN="${CSCHED_BIN:-$HOME/kestrel-build/plain/src}"
WINDOWS="${*:-A B C}"
printf "%-3s %5s %8s %8s %8s %10s %10s %10s %11s\n" win M cpu_util mem_util busy wait_p50_s wait_p95_s wait_mean_s makespan_s
for w in $WINDOWS; do
  for m in 20 30 40 50 60 70 80 100 120 150 200 250 300 400 600 1000; do
    "$BIN/trace_bench" --data data --window "$w" --policies first-fit --machines "$m" 2>/dev/null \
      | awk -v w="$w" '/^RESULT/{
          for(i=1;i<=NF;i++){split($i,kv,"="); v[kv[1]]=kv[2]}
          printf "%-3s %5s %8s %8s %8s %10s %10s %10s %11s\n", w, v["machines"], v["cpu_util"], v["mem_util"], v["busy_fraction"], v["wait_p50_s"], v["wait_p95_s"], v["wait_mean_s"], v["makespan_s"]}'
  done
done
