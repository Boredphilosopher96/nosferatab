#!/usr/bin/env bash
# Where a screencast frame's time goes, with different numbers of threads. Times are in microseconds,
# except style, layout and paint, which are in milliseconds.
set -euo pipefail
cd "$(dirname "$0")/../.."
for qos in "" 1; do
  for threads in "" 1 2 4 8; do
    echo "== threads ${threads:-default} qos ${qos:-default}"
    env ${threads:+BLOOD_THREADS=$threads} ${qos:+NT_QOS=$qos} node harness/perf/video.mjs --browser "$1" --no-chrome --only latency | tail -n +3
  done
done
