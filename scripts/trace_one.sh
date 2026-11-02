#!/usr/bin/env bash
# One trace_bench run, showing only the jobs line and RESULT lines. Args are passed through.
cd "$(dirname "$0")/.."
"${CSCHED_BIN:-$HOME/kestrel-build/plain/src}/trace_bench" --data data "$@" 2>&1 | grep -E '^# jobs|^# M chosen|^RESULT'
