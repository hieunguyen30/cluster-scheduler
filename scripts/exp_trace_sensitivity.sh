#!/usr/bin/env bash
# Does the policy ranking depend on load? Same windows and seeds as exp_trace_placement.sh but
# with FIXED, larger machine counts (lighter load). M values were picked from the M sweep
# (scripts/trace_sweep.sh) BEFORE looking at per-policy results at these points.
set -euo pipefail
cd "$(dirname "$0")/.."
BIN="${CSCHED_BIN:-$HOME/kestrel-build/plain/src}"
SEEDS="${SEEDS:-5}"
OUT=results/trace_sensitivity.txt
{
  echo "# trace placement sensitivity: date=$(date -u +%Y-%m-%dT%H:%MZ) commit=$(git rev-parse --short HEAD)"
  echo "# fixed M per window (lighter than the calibrated ~70% point); compression=60 failures=off seeds=1..$SEEDS"
} > "$OUT"
declare -A MS=([A]="150 300" [B]="150 200" [C]="220 300")
for w in A B C; do
  for m in ${MS[$w]}; do
    for s in $(seq 1 "$SEEDS"); do
      "$BIN/trace_bench" --data data --window "$w" --seed "$s" --machines "$m" \
          --policies best-fit,first-fit,least-loaded,round-robin \
        | grep '^RESULT' | sed "s/^/seed=$s /; s/window=$w /window=$w@M$m /" >> "$OUT"
    done
  done
done
python3 scripts/analyze_trace.py "$OUT" | tee results/trace_sensitivity.md
