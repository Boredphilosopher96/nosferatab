#!/usr/bin/env bash
# Gets a CI machine ready for the web platform tests: the tests, their list and their host names.
set -euo pipefail
cd "$(dirname "$0")"
node bin/wpt.mjs fetch
root=$(node -e "import('./lib/wpt.mjs').then((m) => console.log(m.ROOT))")
kept=../.cache/wpt-manifest.json
if [ -f "$kept" ]; then
  cp "$kept" "$root/MANIFEST.json"
else
  (cd "$root" && ./wpt manifest --no-download -p MANIFEST.json)
  cp "$root/MANIFEST.json" "$kept"
fi
grep -q 'web-platform\.test' /etc/hosts || (cd "$root" && ./wpt make-hosts-file) | sudo tee -a /etc/hosts > /dev/null
