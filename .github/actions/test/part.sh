#!/usr/bin/env bash
# part.sh page|script|native|tests|rest|all: the folders whose tests one of CI's parallel macOS jobs runs, or all for Linux. Everything
# that the others don't name is in the rest, so a new package is never left out. Each line is a `blood test` of its
# own, because one keeps what it knows of each package until it ends: GitHub's Macs have 7 GB, its Linux machines 16,
# and the three packages that are alone on Linux take 14 to 18 GB each. Folders without tests must stay out: for those
# Blood runs the tests of all packages that use them.
set -euo pipefail
page="engine/page engine/layout engine/paint engine/text engine/inspect engine/base engine/canvas"
script="engine/style engine/css engine/script agent"
# Temporary: one test many times, first beside all others, then alone, with every other run on a busy machine.
if [[ $1 == repeat-* ]]; then
  export BLOOD_NO_VERDICT_CACHE=1
  one() { blood test native/v8_tests "$@" < /dev/null 2>&1 | grep -E "ROUND|^listed|^ok|fail|refused" | sed "s/^/$NAME: /" >&2 || true; }
  NAME="$1 whole suite" one
  for i in 1 2 3 4 5 6; do
    busy=()
    if [ $((i % 2)) = 1 ]; then for _ in 1 2 3 4; do yes > /dev/null & busy+=($!); done; fi
    NAME="$1 run $i busy ${#busy[@]}" one -k "costs a heavy page"
    [ ${#busy[@]} = 0 ] || kill "${busy[@]}"
  done
  echo program
  exit 0
fi
case "$1" in
  page) alone="engine/page" all=$page ;;
  script) alone="engine/script agent" all=$script ;;
  native) alone="native/v8_tests program" all=$alone ;;
  tests) alone=tests all=tests ;;
  rest | all)
    [ "$1" = rest ] || page='' script=''
    # A package is a folder of engine/ or native/, or another folder at the top.
    alone="native/v8_tests program tests"
    all=$(git ls-files '*.blood' | xargs grep -l '^test "' | awk -F/ '{ print ($1 == "engine" || $1 == "native" ? $1 "/" $2 : $1) }' | sort -u |
      grep -vxF -f <(tr ' ' '\n' <<< "$page $script") | tr '\n' ' ')
    ;;
  *) echo "part.sh: no part named $1" >&2; exit 2 ;;
esac
[ "$1" = rest ] || printf '%s\n' $alone
together=$(tr ' ' '\n' <<< "$all" | { grep . | grep -vxF -f <(tr ' ' '\n' <<< "$alone") || true; } | tr '\n' ' ')
# An empty line would be a run of everything.
[ -z "$together" ] || echo "$together"
