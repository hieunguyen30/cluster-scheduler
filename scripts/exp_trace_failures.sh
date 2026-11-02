#!/usr/bin/env bash
# Phase 3: replay each window with its REAL machine REMOVE/ADD events driving the failure path,
# paired with the same run with failures off (same window, seed, M, policy).
#   results/trace_failures.txt   raw lines (seeds 1..SEEDS, all four policies, compression 60)
#   results/trace_failures_compression.txt   best-fit, seed 1, compression 1 / 10 / 60
set -euo pipefail
cd "$(dirname "$0")/.."
BIN="${CSCHED_BIN:-$HOME/kestrel-build/plain/src}"
SEEDS="${SEEDS:-5}"
POL=best-fit,first-fit,least-loaded,round-robin
OUT=results/trace_failures.txt
{
  echo "# trace failure benchmark: date=$(date -u +%Y-%m-%dT%H:%MZ) commit=$(git rev-parse --short HEAD)"
  echo "# heartbeat 1 s, SUSPECT 3 s, DEAD 5 s, detector 250 ms (replay time); compression=60 => x60 in trace time"
  echo "# M calibrated as in the placement benchmark (first-fit, 70% bottleneck utilization, failures off)"
} > "$OUT"
for w in A B C; do
  for s in $(seq 1 "$SEEDS"); do
    for mode in off on; do
      "$BIN/trace_bench" --data data --window "$w" --seed "$s" --policies "$POL" --failures "$mode" \
        | grep '^RESULT' | sed "s/^/seed=$s /" >> "$OUT"
    done
  done
done
OUT2=results/trace_failures_compression.txt
echo "# best-fit, seed 1: same real removals, heartbeat settings fixed in replay time, compression varied" > "$OUT2"
for w in A B C; do
  for c in 1 10 60; do
    "$BIN/trace_bench" --data data --window "$w" --seed 1 --policies best-fit --failures on \
        --compression "$c" | grep '^RESULT' | sed "s/^/compression=$c /" >> "$OUT2"
  done
done
python3 scripts/analyze_failures.py "$OUT" "$OUT2" | tee results/trace_failures.md
