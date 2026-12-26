#!/usr/bin/env bash
# Builds the native libraries that the Blood packages in native/ link:
#
#   native/v8/lib/libnt_v8.a       V8 with ICU and Temporal, behind nt_v8_*
#   native/skia/lib/libnt_sk.a     Skia's CPU rasterizer and codecs, behind nt_sk_*
#   native/text/lib/libnt_text.a   HarfBuzz and ICU, behind nt_hb_* and nt_icu_*
#
# Each one is a single object file whose only visible symbols are the functions in its header. V8
# and Skia bring different C++ runtimes and two copies of ICU, and this keeps them apart.
#
# Both copies of ICU are version 78 and read the same data, 10 MB. It is V8's, as Chromium has it, in a
# library of its own, libnt_icudata.a. v8 and text each get a copy of that file, so that either can be
# built and tested alone. The linker takes the first one it finds, so the program has the data once.
#
# Usage: native/deps/build.sh [v8] [skia] [text]     (default: all)
# Needs Clang, git, curl, unzip and, for V8, cargo. Downloads go to native/deps/cache, or to
# $NT_DEPS_CACHE. A library is rebuilt only when something it is made from has changed.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
native=$(dirname "$here")
cache=${NT_DEPS_CACHE:-$here/cache}
mkdir -p "$cache"

case "$(uname -s)-$(uname -m)" in
  Darwin-arm64) os=macos; rust_target=aarch64-apple-darwin ;;
  Linux-x86_64) os=linux; rust_target=x86_64-unknown-linux-gnu ;;
  *) echo "native/deps: unsupported machine $(uname -sm)" >&2; exit 1 ;;
esac
cxx=${NT_CXX:-clang++}
# Skia and Chromium round every product and sum by itself. On arm64 the compiler would fuse them.
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Werror -fno-exceptions -fno-rtti -fvisibility=hidden -ffunction-sections -fdata-sections)
if [ $os = macos ]; then
  export MACOSX_DEPLOYMENT_TARGET=15.0
  flags+=(-arch arm64)
else
  flags+=(-fPIC)
fi

sha256() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
locked() { # name field
  awk -F'|' -v n="$1" -v o=$os -v f="$2" '$1 == n && ($2 == o || $2 == "any") { print $f; exit }' "$here/lock.txt"
}

# Downloads a pinned file and prints its path.
file() {
  local want url out
  want=$(locked "$1" 3) url=$(locked "$1" 4)
  out=$cache/$want
  if [ ! -f "$out" ]; then
    echo "download $url" >&2
    curl -fsSL --retry 4 --retry-all-errors -o "$out.part" "$url"
    if [ "$(sha256 "$out.part" | cut -d' ' -f1)" != "$want" ]; then
      echo "native/deps: checksum mismatch for $url" >&2
      rm -f "$out.part"
      exit 1
    fi
    mv "$out.part" "$out"
  fi
  echo "$out"
}

# Checks out some folders of a repository at a pinned commit, and prints the path.
headers() { # name pattern...
  local name=$1 commit url out
  shift
  commit=$(locked "$name" 3) url=$(locked "$name" 4)
  out=$cache/$name-$commit
  if [ ! -d "$out" ]; then
    echo "fetch $url" >&2
    rm -rf "$out.part"
    git init -q "$out.part"
    git -C "$out.part" config core.sparseCheckout true
    printf '%s\n' "$@" > "$out.part/.git/info/sparse-checkout"
    git -C "$out.part" remote add origin "$url"
    git -C "$out.part" fetch -q --depth 1 --filter=blob:none origin "$commit" >&2
    git -C "$out.part" -c advice.detachedHead=false checkout -q FETCH_HEAD >&2
    mv "$out.part" "$out"
  fi
  echo "$out"
}

unpacked_skia() {
  local zip dir
  zip=$(file skia)
  dir=$zip.d
  if [ ! -d "$dir" ]; then
    rm -rf "$dir.part"
    mkdir "$dir.part"
    unzip -q "$zip" -d "$dir.part"
    mv "$dir.part" "$dir"
  fi
  echo "$dir/build"
}

compile() { # out-dir source flags...
  local out=$1 src=$2
  shift 2
  "$cxx" "${flags[@]}" "$@" -c "$src" -o "$out/$(basename "$src" .cc).o"
}

# seal OUT HEADER PREFIX INPUT...: links the inputs into one object that shows only the
# functions named in HEADER.
seal() {
  local out=$1 header=$2 prefix=$3 tmp name
  shift 3
  tmp=$(dirname "$1")
  grep -oE "\b(${prefix})[a-z0-9_]+\(" "$header" | tr -d '(' | sort -u > "$tmp/names"
  if [ $os = macos ]; then
    sed 's/^/_/' "$tmp/names" > "$tmp/exports"
    "$cxx" -arch arm64 -r -nostdlib -Wl,-exported_symbols_list,"$tmp/exports" -o "$tmp/sealed.o" "$@"
    strip -S "$tmp/sealed.o"
    droppable "$tmp/sealed.o" "$out"
  else
    ld -r --force-group-allocation --gc-sections $(sed 's/^/-u /' "$tmp/names") -o "$tmp/linked.o" --start-group "$@" --end-group
    objcopy --strip-debug --keep-global-symbols="$tmp/names" "$tmp/linked.o" "$tmp/sealed.o"
  fi
  mkdir -p "$(dirname "$out")"
  rm -f "$out"
  ar rcs "$out" "$tmp/sealed.o"
  # Every function of the header must be defined, or the failure would only show up in Blood.
  nm -g "$out" 2>/dev/null | awk '$2 ~ /[TDS]/ { sub(/^_/, "", $3); print $3 }' | sort -u > "$tmp/defined"
  name=$(comm -23 "$tmp/names" "$tmp/defined")
  if [ -n "$name" ]; then echo "native/deps: not defined in $out: $name" >&2; rm -f "$out"; exit 1; fi
  # V8 functions with a std type in their signature compile here but are not in the archive.
  name=$(nm "$out" 2>/dev/null | awk 'NF > 1 && $(NF-1) == "U" { print $NF }' | grep -E '^_*Z.*(2v8|12v8_inspector|Sk[A-Z])|^_?(hb|v8|temporal)_' | grep -v '^_v8_Default_embedded_blob_' || true)
  if [ -n "$name" ]; then echo "native/deps: undefined in $out: $name" >&2; rm -f "$out"; exit 1; fi
  if nm "$out" 2>/dev/null | grep -E ' [^U] _?icudt[0-9]+_dat$'; then echo "native/deps: $out has ICU's data in it" >&2; rm -f "$out"; exit 1; fi
}

# icu_data TMP OUT: makes a library of the data in $TMP/libv8.a, without the parts nobody reads.
icu_data() {
  local tmp=$1 out=$2 section symbol=icudt78_dat
  clang -O2 -Wall -Werror "$here/icu_data.c" -o "$tmp/icu_data"
  "$tmp/icu_data" "$tmp/libv8.a" "$tmp/icu.dat"
  if [ $os = macos ]; then section=__TEXT,__const symbol=_$symbol; else section='.rodata,"a"'; fi
  {
    printf '.section %s\n.globl %s\n.p2align 4\n%s:\n.incbin "%s"\n' "$section" $symbol $symbol "$tmp/icu.dat"
    # Otherwise the linker would ask for a stack that can run code.
    if [ $os = linux ]; then printf '.type %s, @object\n.size %s, . - %s\n.section .note.GNU-stack,"",@progbits\n' $symbol $symbol $symbol; fi
  } > "$tmp/icu_data.s"
  clang $([ $os = macos ] && echo -arch arm64) -c "$tmp/icu_data.s" -o "$tmp/nt_icudata.o"
  mkdir -p "$(dirname "$out")"
  rm -f "$out"
  ar rcs "$out" "$tmp/nt_icudata.o"
}
# without_data ARCHIVE: takes ICU's data out of an archive, so that the sealed object asks for it.
without_data() {
  local member
  member=$(ar t "$1" | grep 'icudtl_dat\.o$')
  ar d "$1" "$member"
  ranlib "$1"
}
# Apple's linker drops unused functions only from objects that allow it (MH_SUBSECTIONS_VIA_SYMBOLS), and
# an object that it joins from many allows it only if each of them did.
droppable() { # OBJECT NAME
  otool -hv "$1" | grep SUBSECTIONS_VIA_SYMBOLS > /dev/null ||
    echo "native/deps: warning: the linker will keep every unused function of $(basename "$2"), as one of its parts can't be split" >&2
}

build_v8() {
  local tmp=$1 inc lib
  inc=$(headers v8-headers /include/ '/LICENSE*')/include
  gunzip -c "$(file v8-lib)" > "$tmp/libv8.a"
  icu_data "$tmp" "$native/v8/lib/libnt_icudata.a"
  without_data "$tmp/libv8.a"
  if [ $os = macos ]; then
    # V8's own machine code can't be split, so it stays outside the sealed object: see droppable.
    ar p "$tmp/libv8.a" embedded.o > "$tmp/nt_v8_embedded.o"
    ar d "$tmp/libv8.a" embedded.o
    ranlib "$tmp/libv8.a"
  fi
  # The archive is built with compressed pointers, and the headers must know: heaps are a third smaller.
  for src in nt_v8 nt_v8_inspector; do
    compile "$tmp" "$native/v8/$src.cc" -isystem "$inc" -DV8_COMPRESS_POINTERS -DV8_31BIT_SMIS_ON_64BIT_ARCH
  done
  # V8's Temporal is a Rust library that rusty_v8 leaves to its embedder.
  CARGO_TARGET_DIR=$cache/cargo cargo build --quiet --release --locked --target $rust_target --manifest-path "$here/temporal/Cargo.toml"
  seal "$native/v8/lib/libnt_v8.a" "$native/v8/nt_v8.h" nt_v8_ \
    "$tmp/nt_v8.o" "$tmp/nt_v8_inspector.o" "$tmp/libv8.a" "$cache/cargo/$rust_target/release/libnt_temporal.a"
  if [ $os = macos ]; then
    clang -arch arm64 -O2 -Wall -Werror -c "$native/v8/nt_v8_rust.c" -o "$tmp/nt_v8_rust.o"
    ar rcs "$native/v8/lib/libnt_v8.a" "$tmp/nt_v8_rust.o" "$tmp/nt_v8_embedded.o"
  fi
}
skia_libs() { echo "$1"/*-gpu/lib/Release/*; }
build_skia() {
  local tmp=$1 sk
  sk=$(unpacked_skia)
  for src in "$native"/skia/*.cc; do compile "$tmp" "$src" -isystem "$sk/include"; done
  # libskia leaves out the operations on paths. libsksg has them, beside copies of what libskia has.
  seal "$native/skia/lib/libnt_sk.a" "$native/skia/nt_sk.h" nt_sk_ "$tmp"/nt_sk*.o "$(skia_libs "$sk")/libskia.a" "$(skia_libs "$sk")/libsksg.a"
}
build_text() {
  local tmp=$1 sk hb icu
  sk=$(unpacked_skia)
  hb=$(headers harfbuzz-headers '/src/hb*.h' /COPYING)
  icu=$(headers icu-headers /icu4c/source/common/unicode/ /icu4c/source/i18n/unicode/ /LICENSE)/icu4c/source
  gunzip -c "$(file v8-lib)" > "$tmp/libv8.a"
  icu_data "$tmp" "$native/text/lib/libnt_icudata.a"
  cp "$(skia_libs "$sk")/libskunicode_icu.a" "$tmp/libicu.a"
  chmod u+w "$tmp/libicu.a"
  without_data "$tmp/libicu.a"
  # Skia's build of ICU has no version suffix on its functions.
  compile "$tmp" "$native/text/nt_text.cc" -DU_DISABLE_RENAMING=1 -isystem "$hb/src" -isystem "$icu/common" -isystem "$icu/i18n"
  seal "$native/text/lib/libnt_text.a" "$native/text/nt_text.h" 'nt_hb_|nt_icu_' \
    "$tmp/nt_text.o" "$(skia_libs "$sk")/libskshaper.a" "$tmp/libicu.a"
}

[ $# -gt 0 ] || set -- v8 skia text
for lib in "$@"; do
  case $lib in v8|skia|text) ;; *) echo "native/deps: no library named $lib" >&2; exit 2 ;; esac
  stamp=$native/$lib/lib/stamp
  want=$( (cat "$here/lock.txt" "$here/build.sh" "$here/icu_data.c" "$here"/temporal/Cargo.* "$native/$lib"/*.c* "$native/$lib"/*.h "$native/skia/nt_sk.h"; "$cxx" --version) | sha256 | cut -d' ' -f1)
  if [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$want" ]; then echo "$lib: up to date"; continue; fi
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
  build_$lib "$work"
  rm -rf "$work"
  echo "$want" > "$stamp"
  echo "$lib: built"
done
