#!/usr/bin/env bash
# Final verification: clean plain build (warning count), then ASan+UBSan and TSan test runs.
cd "$(dirname "$0")/.."
rm -rf "${CSCHED_BUILD_ROOT:-$HOME/csched-build}/plain"
for mode in plain asan tsan; do
  echo "== $mode"
  bash scripts/summarize.sh "$mode"
done
bash scripts/count_warnings.sh plain
echo "sanitizer reports: $(cat /tmp/csched_asan.log /tmp/csched_tsan.log | grep -cE 'WARNING: ThreadSanitizer|ERROR: AddressSanitizer|runtime error')"
