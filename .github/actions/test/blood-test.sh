#!/usr/bin/env bash
# Runs all tests on one machine, in several runs of the compiler. See part.sh.
set -euo pipefail
folders=$(.github/actions/test/part.sh all)
failed=0
while read -r line; do
  echo "blood test $line"
  # shellcheck disable=SC2086 # Several folders.
  blood test $line < /dev/null || failed=1
done <<< "$folders"
exit $failed
