#!/usr/bin/env bash
# Prints when each frame of a live view was due, drawn, sent and received. Builds a program of its own for that,
# whose screencast frames carry these times in place of the page's size and scroll position.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
here=harness/perf/late-frames
export NOSFERATAB_HOME
NOSFERATAB_HOME=$(mktemp -d)
git apply $here/times.patch
trap 'git apply -R $here/times.patch; rm -rf "$NOSFERATAB_HOME"' EXIT
tools/build.sh out/late-frames >&2
node $here/late.mjs out/late-frames
