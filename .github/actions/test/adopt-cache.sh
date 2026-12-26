#!/usr/bin/env bash
# Makes Blood accept the cache that another machine saved. Blood keeps what it knows about a checkout
# only while the folder is the very same one, by its number on the disk and the time it was made, and a
# fresh machine always has another. What the cache holds is found by content, so it is just as right
# here. The runs on main start without a cache, so they would show it if that were ever wrong.
# If a new version of Blood keeps this differently, it starts from nothing, as it does without this.
set -euo pipefail
root=$(git rev-parse --show-toplevel)
made=$(stat -c %w "$root") # 2026-12-26 02:43:46.123456789 +0000
nanos=${made#*.}
for f in "${XDG_CACHE_HOME:-$HOME/.cache}"/blood/v1/ws/*/origin; do
  [ -f "$f" ] || continue
  new=$(jq -c --arg root "$root" --argjson dev "$(stat -c %d "$root")" --argjson low "$(stat -c %i "$root")" \
    --argjson sec "$(stat -c %W "$root")" --argjson nsec "$((10#${nanos%% *}))" \
    'if .version == 1 and .physical_path == $root then .file_id = {dev: $dev, low: $low, high: 0} | .birth = {sec: $sec, nsec: $nsec} else . end' "$f")
  echo "$new" > "$f"
done
