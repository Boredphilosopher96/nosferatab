#!/usr/bin/env bash
# Every baseline in one go, for a quiet Apple silicon Mac. Takes about five minutes after the
# downloads, which stay in harness/.cache and native/deps/cache.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p ../out
{ sw_vers; sysctl -n machdep.cpu.brand_string hw.memsize; pmset -g batt | head -1; uptime; } | tee ../out/machine.txt
floor/run.sh 2>&1 | tee ../out/floor.txt
node perf.mjs --runs "${RUNS:-15}" "$@" 2>&1 | tee ../out/perf.txt
uptime | tee -a ../out/machine.txt
