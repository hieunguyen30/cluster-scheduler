#!/usr/bin/env bash
# Phase 2 benchmark: every window x every policy x SEEDS machine samples, failures off.
# M is calibrated per (window, seed) with first-fit (largest M reaching 70% bottleneck util).
# Raw output: results/trace_placement.txt; summary: results/trace_placement.md
set -euo pipefail
cd "$(dirname "$0")/.."
BIN="${CSCHED_BIN:-$HOME/kestrel-build/plain/src}"
SEEDS="${SEEDS:-5}"
OUT=results/trace_placement.txt
mkdir -p results
{
  echo "# trace placement benchmark: date=$(date -u +%Y-%m-%dT%H:%MZ) commit=$(git rev-parse --short HEAD)"
  echo "# host: $(nproc) cpus, $(uname -sr); compiler: $(c++ --version | head -1)"
  echo "# settings: compression=60 failures=off target_util=0.70 calibrate_policy=first-fit seeds=1..$SEEDS"
} > "$OUT"
for w in A B C; do
  for s in $(seq 1 "$SEEDS"); do
    "$BIN/trace_bench" --data data --window "$w" --seed "$s" \
        --policies best-fit,first-fit,least-loaded,round-robin \
      | grep -E '^# (M chosen|machines|sample capacity|jobs)|^RESULT' | sed "s/^/seed=$s /" >> "$OUT"
  done
done
python3 scripts/analyze_trace.py "$OUT" | tee results/trace_placement.md
