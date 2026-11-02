#!/usr/bin/env bash
# Run trace_windows.sh with all four policies and show only the header facts and RESULT lines.
cd "$(dirname "$0")/.."
bash scripts/trace_windows.sh --policies best-fit,first-fit,least-loaded,round-robin "$@" 2>&1 \
  | grep -E '^# M chosen|^# machines:|^# sample capacity|^# jobs:|^RESULT'
