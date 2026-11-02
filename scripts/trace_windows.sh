#!/usr/bin/env bash
# Loader + sample summary for windows A, B, C (one cheap best-fit replay each, failures off).
# Usage: scripts/trace_windows.sh [extra trace_bench flags]
cd "$(dirname "$0")/.."
BIN="${CSCHED_BIN:-$HOME/kestrel-build/plain/src}"
for w in A B C; do
  "$BIN/trace_bench" --data data --window "$w" --policies best-fit "$@"
  echo
done
