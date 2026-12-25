#!/usr/bin/env bash
# Usage: run.sh REPO  (a checkout whose native/deps/build.sh skia has run)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd) repo=$1
cache=${NT_DEPS_CACHE:-$repo/native/deps/cache}
for sk in "$cache"/*.d/build; do if [ -d "$sk/include" ]; then break; fi; done
lib=$(ls "$sk"/*-gpu/lib/Release/*/libskia.a)
if [ "$(uname)" = Darwin ]; then
  libs="-framework CoreFoundation -framework CoreGraphics -framework CoreText -framework Foundation -framework ImageIO -Wl,-dead_strip"
else libs="-lfontconfig -lm -lpthread -ldl -Wl,--gc-sections"; fi
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
clang++ $(grep -oE 'std=[a-z0-9+]+' "$repo/native/deps/build.sh" | head -1 | sed 's/^/-/') -fno-rtti -fno-exceptions -O2 -I "$repo/native/skia" -isystem "$sk/include" "$here/probe.cc" "$lib" $libs -o "$out/probe"
"$out/probe" "$here"
