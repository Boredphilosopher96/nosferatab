#!/usr/bin/env bash
# Prints the fixed costs that no design of ours can remove: a bare process, V8, and system fonts.
# Downloads the V8 that native/deps/lock.txt pins, unless its cache already has it.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
cache=${NT_DEPS_CACHE:-$root/native/deps/cache}
out=${HARNESS_CACHE:-$root/harness/.cache}/floor
lock=${NT_LOCK:-$root/native/deps/lock.txt}
mkdir -p "$cache" "$out"
case $(uname -s) in Darwin) os=macos ;; *) os=linux ;; esac
locked() { awk -F'|' -v n="$1" -v o=$os -v f="$2" '$1 == n && ($2 == o || $2 == "any") { print $f; exit }' "$lock"; }
sha256() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }

lib=$cache/$(locked v8-lib 3)
if [ ! -f "$lib" ]; then
  curl -fsSL --retry 4 -o "$lib.part" "$(locked v8-lib 4)"
  [ "$(sha256 "$lib.part")" = "$(locked v8-lib 3)" ] || { echo "checksum mismatch for V8" >&2; exit 1; }
  mv "$lib.part" "$lib"
fi
headers=$cache/v8-headers-$(locked v8-headers 3)
if [ ! -d "$headers" ]; then
  rm -rf "$headers.part"
  git init -q "$headers.part"
  git -C "$headers.part" fetch -q --depth 1 --filter=blob:none "$(locked v8-headers 4)" "$(locked v8-headers 3)"
  git -C "$headers.part" -c advice.detachedHead=false checkout -q FETCH_HEAD -- include
  mv "$headers.part" "$headers"
fi
if [ ! -x "$out/v8" ] || [ "$here/v8.cc" -nt "$out/v8" ]; then
  gunzip -c "$lib" > "$out/libv8.a"
  # The archive refers to Rust callbacks and Temporal, which nothing here calls.
  if [ $os = macos ]; then loose=(-Wl,-dead_strip -Wl,-undefined,dynamic_lookup -framework CoreFoundation)
  else loose=(-no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all -lpthread -ldl); fi
  clang++ -std=c++20 -O2 -fno-rtti -fno-exceptions -isystem "$headers/include" "$here/v8.cc" "$out/libv8.a" "${loose[@]}" -o "$out/v8"
  rm "$out/libv8.a"
fi

echo "## V8, stage by stage"
"$out/v8" make-snap
for v in plain eager lazy snap; do echo "$v"; "$out/v8" $v; done
echo "## V8 from start to the end of a small script: median of 9"
quick() { for _ in 1 2 3 4 5 6 7 8 9; do QUICK=1 "$out/v8" "$@" 2>&1; done | sort -n | sed -n 5p | tr '\n' ' '; echo " $*"; }
for v in plain eager lazy snap; do quick $v; done
for f in --single-threaded --single-threaded-gc --no-short-builtin-calls --max-semi-space-size=1 --no-maglev --jitless \
  --lite-mode --optimize-for-size --memory-saver-mode --no-verify-snapshot-checksum; do quick snap $f; done
if [ $os = macos ]; then
  echo "## System fonts, three runs"
  cc -O2 -o "$out/coretext" "$here/coretext.c" -framework CoreText -framework CoreGraphics -framework CoreFoundation
  for _ in 1 2 3; do "$out/coretext"; echo; done
fi
