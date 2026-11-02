#!/usr/bin/env bash
# Count compiler warnings in a build log written by scripts/summarize.sh (/tmp/csched_<mode>.log).
# For a meaningful count the build directory must have been built from scratch.
mode="${1:-plain}"
log="/tmp/csched_$mode.log"
[ -f "$log" ] || { echo "no log $log"; exit 1; }
echo "$mode: $(grep -c 'warning:' "$log") warning lines, $(grep -c 'Building CXX object' "$log") objects compiled"
grep 'warning:' "$log" | sed -E 's#^.*/(src|tests)/#\1/#' | sort | uniq -c | head -20
