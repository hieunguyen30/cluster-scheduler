#!/usr/bin/env bash
# Age-based escalation for RESERVE backfill (SchedulerOptions::escalate_after), on the real trace.
# Same windows / seeds / M calibration as exp_trace_backfill.sh. Failures off.
#   results/trace_escalate.txt  every policy x {FIFO, RESERVE with escalate-after T in TRACE s}
#   results/trace_escalate.md   summary (scripts/analyze_escalate.py)
# Runs the (window, seed) pairs in parallel: JOBS=<n> (default: all cores).
set -euo pipefail
cd "$(dirname "$0")/.."
BIN="${CSCHED_BIN:-$HOME/csched-build/plain/src}"
SEEDS="${SEEDS:-5}"
JOBS="${JOBS:-$(nproc)}"
POL=best-fit,first-fit,least-loaded,round-robin
ESC="${ESC:-0,600,1200,2400,4800}"
OUT=results/trace_escalate.txt
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
run() {  # window seed
  "$BIN/trace_bench" --data data --window "$1" --seed "$2" --policies "$POL" \
      --backfill none,reserve --escalate-after-s "$ESC" | grep '^RESULT' | sed "s/^/seed=$2 /" \
      > "$TMP/$1.$2"
}
export -f run
export BIN POL ESC TMP
for w in A B C; do for s in $(seq 1 "$SEEDS"); do echo "$w $s"; done; done \
  | xargs -P "$JOBS" -n 2 bash -c 'run "$0" "$1"'
{
  echo "# trace escalation benchmark, failures off: date=$(date -u +%Y-%m-%dT%H:%MZ)"
  echo "# compression=60 target_util=0.70 calibrate_policy=first-fit (FIFO) seeds=1..$SEEDS escalate_s=$ESC"
  cat "$TMP"/*
} > "$OUT"
python3 scripts/analyze_escalate.py "$OUT" | tee results/trace_escalate.md
