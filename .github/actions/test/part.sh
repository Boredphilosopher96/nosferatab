#!/usr/bin/env bash
# part.sh PAGE|SCRIPT|REST: the folders whose tests one of CI's parallel macOS jobs runs. Everything that the
# first two don't name is in the rest, so a new package is never left out.
set -euo pipefail
page="engine/page engine/layout engine/paint engine/text engine/inspect engine/base engine/canvas"
script="engine/style engine/css engine/script agent"
case "$1" in
  page) echo "$page" ;;
  script) echo "$script" ;;
  rest)
    # A package is a folder of engine/, or another folder at the top.
    git ls-files '*.blood' | xargs grep -l '^test "' | awk -F/ '{ print ($1 == "engine" ? $1 "/" $2 : $1) }' | sort -u |
      grep -vxF -f <(tr ' ' '\n' <<< "$page $script") | tr '\n' ' '
    ;;
  *) echo "part.sh: no part named $1" >&2; exit 2 ;;
esac
