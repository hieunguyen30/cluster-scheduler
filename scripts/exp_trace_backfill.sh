#!/usr/bin/env bash
# Scheduler improvements on the real trace, same windows / seeds / M as the placement benchmark.
#   results/trace_backfill.txt  failures off; every policy x backfill none / reserve / greedy
#   results/trace_fresh.txt     failures on (real REMOVEs); backfill none / reserve, each with the
#                               heartbeat-freshness filter off (0) and on (1500 ms, heartbeat 1 s)
# M is calibrated with strict FIFO first-fit in every run, so all variants share the machines.
set -euo pipefail
cd "$(dirname "$0")/.."
BIN="${CSCHED_BIN:-$HOME/csched-build/plain/src}"
SEEDS="${SEEDS:-5}"
POL=best-fit,first-fit,least-loaded,round-robin
header() {
  echo "# $1: date=$(date -u +%Y-%m-%dT%H:%MZ) commit=$(git rev-parse --short HEAD)"
  echo "# compression=60 target_util=0.70 calibrate_policy=first-fit (FIFO) seeds=1..$SEEDS"
}
OUT=results/trace_backfill.txt
header "trace backfill benchmark, failures off" > "$OUT"
for w in A B C; do
  for s in $(seq 1 "$SEEDS"); do
    "$BIN/trace_bench" --data data --window "$w" --seed "$s" --policies "$POL" \
        --backfill none,reserve,greedy | grep '^RESULT' | sed "s/^/seed=$s /" >> "$OUT"
  done
done
OUT2=results/trace_fresh.txt
header "trace freshness-filter benchmark, failures on (heartbeat 1 s, SUSPECT 3 s, DEAD 5 s)" > "$OUT2"
for w in A B C; do
  for s in $(seq 1 "$SEEDS"); do
    for fresh in 0 1500; do
      "$BIN/trace_bench" --data data --window "$w" --seed "$s" --policies "$POL" --failures on \
          --backfill none,reserve --fresh-heartbeat-ms "$fresh" \
        | grep '^RESULT' | sed "s/^/seed=$s /" >> "$OUT2"
    done
  done
done
python3 scripts/analyze_backfill.py "$OUT" "$OUT2" | tee results/trace_backfill.md
