#!/usr/bin/env bash
# part.sh PAGE|SCRIPT|REST: the folders whose tests one of CI's parallel macOS jobs runs. Everything that the
# first two don't name is in the rest, so a new package is never left out. Each line is a `blood test` of its
# own: the tests of the whole browser take most of a machine's memory to compile, and GitHub's Macs have 7 GB.
set -euo pipefail
page="engine/page engine/layout engine/paint engine/text engine/inspect engine/base engine/canvas"
script="engine/style engine/css engine/script agent"
case "$1" in
  page) alone="engine/page" all=$page ;;
  script) alone="engine/script agent" all=$script ;;
  rest)
    # A package is a folder of engine/ or native/, or another folder at the top.
    alone="native/v8_tests program tests"
    all=$(git ls-files '*.blood' | xargs grep -l '^test "' | awk -F/ '{ print ($1 == "engine" || $1 == "native" ? $1 "/" $2 : $1) }' | sort -u |
      grep -vxF -f <(tr ' ' '\n' <<< "$page $script") | tr '\n' ' ')
    ;;
  *) echo "part.sh: no part named $1" >&2; exit 2 ;;
esac
printf '%s\n' $alone
tr ' ' '\n' <<< "$all" | grep . | grep -vxF -f <(tr ' ' '\n' <<< "$alone") | tr '\n' ' '
echo
