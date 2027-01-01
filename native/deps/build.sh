#!/usr/bin/env bash
# Builds the native libraries that the Blood packages in native/ link:
#
#   native/v8/lib/libnt_v8.a       V8 with ICU and Temporal, behind nt_v8_*
#   native/skia/lib/libnt_sk.a     Skia's CPU rasterizer and codecs, behind nt_sk_*, compiled from the
#                                  commit and with the settings of Chromium: native/deps/skia
#   native/text/lib/libnt_text.a   HarfBuzz and ICU, behind nt_hb_* and nt_icu_*
#   native/crypto/lib/libnt_crypto.a  BoringSSL's keys and ciphers at the commit of Chromium, behind nt_crypto_*
#   native/tls/lib/libnt_unpack.a  Brotli's and Zstandard's decoders at the commits of Chromium, behind nt_unpack_*,
#                                  and on Linux curl with BoringSSL
#   native/libc/lib                on Linux, the glibc that the program is linked against
#
# Each one is a single object file whose only visible symbols are the functions in its header. V8
# and Skia bring different C++ runtimes and two copies of ICU, and this keeps them apart.
#
# Usage: native/deps/build.sh [v8] [skia] [text] [crypto] [tls] [libc]     (default: all)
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
  Linux-aarch64) os=linux; rust_target=aarch64-unknown-linux-gnu ;;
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
# Chromium's builds never fuse a multiplication with an addition, which rounds differently.
flags+=(-ffp-contract=off)
# Failed checks name their source file. Without this the program would hold the folders of whoever built it, and with
# them often a person's name.
flags+=("-ffile-prefix-map=$native=native" "-ffile-prefix-map=$cache=deps")

sha256() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
machine=$os-$(uname -m)
locked() { # name field
  awk -F'|' -v n="$1" -v m=$machine -v o=$os -v f="$2" '$1 == n && ($2 == m || $2 == o || $2 == "any") { print $f; exit }' "$here/lock.txt"
}

# Downloads a pinned file and prints its path.
file() { pinned "$(locked "$1" 3)" "$(locked "$1" 4)"; }
pinned() { # sha256 address
  local want=$1 url=$2 out=$cache/$1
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
  # Also when an earlier version of this script took fewer files.
  if [ "$(cat "$out/.git/info/sparse-checkout" 2>/dev/null)" != "$(printf '%s\n' "$@")" ]; then
    echo "fetch $url" >&2
    rm -rf "$out.part" "$out"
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
  # Only the linker on macOS refuses to show a hidden function, so this finds it anywhere.
  if grep -q '^#define NT_API' "$header" && grep -nE "^[a-z].*\b(${prefix})[a-z0-9_]+\(" "$header"; then
    echo "$header: these functions need NT_API" >&2
    return 1
  fi
  if [ $os = macos ]; then
    sed 's/^/_/' "$tmp/names" > "$tmp/exports"
    "$cxx" -arch arm64 -r -nostdlib -Wl,-exported_symbols_list,"$tmp/exports" -o "$tmp/sealed.o" "$@"
    strip -S "$tmp/sealed.o"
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
  name=$(nm "$out" 2>/dev/null | awk 'NF > 1 && $(NF-1) == "U" { print $NF }' | grep -E '^_*Z.*(2v8|12v8_inspector|Sk[A-Z])|^_?(hb|v8|temporal|wuffs|png|jpeg|FT)_|^_?WebP' || true)
  if [ -n "$name" ]; then echo "native/deps: undefined in $out: $name" >&2; rm -f "$out"; exit 1; fi
}

build_v8() {
  local tmp=$1 inc lib
  inc=$(headers v8-headers /include/ '/LICENSE*')/include
  gunzip -c "$(file v8-lib)" > "$tmp/libv8.a"
  # Its Abseil sleeps for 3 ms at the start of the first isolate, to measure the processor's clock. nt_v8.cc has another
  # function of this name.
  if [ $machine = linux-x86_64 ]; then objcopy --weaken-symbol=_ZN4absl13base_internal19NominalCPUFrequencyEv "$tmp/libv8.a"; fi
  # Its malloc and new are to be the program's: nt_v8_heap.cc. A weak definition gives way to the one there, and calls of
  # mallopt from our side must not end in V8's, which does nothing.
  local heap=()
  if [ $os != macos ]; then
    compile "$tmp" "$native/v8/nt_v8_heap.cc"
    heap=("$tmp/nt_v8_heap.o")
    nm "${heap[0]}" | sed -n 's/.* T nt_own_\(.*\)/\1 nt_own_\1/p' > "$tmp/own"
    printf 'mallopt nt_unused_mallopt\nmallinfo nt_unused_mallinfo\n' >> "$tmp/own"
    objcopy --redefine-syms="$tmp/own" "$tmp/libv8.a"
    cut -d' ' -f2 "$tmp/own" > "$tmp/own-names"
    objcopy --weaken-symbols="$tmp/own-names" "$tmp/libv8.a"
  fi
  # The archive is built with compressed pointers, and the headers must know: heaps are a third smaller.
  # The rest is as in the library's own arguments, which are next to it with .gn at the end of the name.
  local defs=(-DV8_COMPRESS_POINTERS -DV8_COMPRESS_POINTERS_IN_SHARED_CAGE -DV8_31BIT_SMIS_ON_64BIT_ARCH -DV8_ENABLE_SANDBOX
    -DV8_ARRAY_BUFFER_INTERNAL_FIELD_COUNT=0 -DV8_ARRAY_BUFFER_VIEW_INTERNAL_FIELD_COUNT=0 -DV8_PROMISE_INTERNAL_FIELD_COUNT=0)
  # The library with V8's checks (native/deps/v8/build.sh DIR checks) has larger classes in its headers.
  if [[ $(locked v8-lib 4) == *-checks.a.gz ]]; then defs+=(-DV8_ENABLE_MEMORY_ACCOUNTING_CHECKS); fi
  for src in nt_v8 nt_v8_ahead nt_v8_cbor nt_v8_code nt_v8_inspector nt_v8_sources nt_v8_watch; do
    # $want has all that this library is made from. Kept bytecode is only good for the same one.
    compile "$tmp" "$native/v8/$src.cc" -isystem "$inc" "${defs[@]}" "-DNT_V8_BUILD=\"$want\""
  done
  # V8's Temporal is a Rust library that rusty_v8 leaves to its embedder.
  local sep=$'\x1f' rust
  rust=$(cd "$here/temporal" && rustc --print sysroot)
  CARGO_ENCODED_RUSTFLAGS="--remap-path-prefix=$here=native/deps$sep--remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo$sep--remap-path-prefix=$rust=rust" \
    CARGO_TARGET_DIR=$cache/cargo cargo build --quiet --release --locked --target $rust_target --manifest-path "$here/temporal/Cargo.toml"
  seal "$native/v8/lib/libnt_v8.a" "$native/v8/nt_v8.h" nt_v8_ \
    "$tmp/nt_v8.o" "$tmp/nt_v8_ahead.o" "$tmp/nt_v8_cbor.o" "$tmp/nt_v8_code.o" "$tmp/nt_v8_inspector.o" "$tmp/nt_v8_sources.o" "$tmp/nt_v8_watch.o" ${heap[@]+"${heap[@]}"} "$tmp/libv8.a" "$cache/cargo/$rust_target/release/libnt_temporal.a"
  if [ $os = macos ]; then
    clang -arch arm64 -O2 -Wall -Werror -c "$native/v8/nt_v8_rust.c" -o "$tmp/nt_v8_rust.o"
    ar rcs "$native/v8/lib/libnt_v8.a" "$tmp/nt_v8_rust.o"
  fi
}
skia_libs() { if [ $machine = linux-aarch64 ]; then below_libs "$1"/*-gpu/lib/Release/*; else echo "$1"/*-gpu/lib/Release/*; fi; }
# The package has nothing for Linux on ARM, so what is below Skia is compiled here, once, and kept like Skia.
below_libs() {
  local want out from
  want=$( (cat "$here/below/build.sh" "$here"/skia/third_party/*; grep -E '^(skia|png|jpeg|webp|wuffs|freetype|harfbuzz|icu|zlib)' "$here/lock.txt"; "$cxx" --version) | sha256 | cut -c1-16)
  out=$cache/below-$want
  if [ ! -d "$out" ]; then
    echo "compile what is below Skia" >&2
    from=$(mktemp -d)
    ln -s "$(headers png-source '/*.c' '/*.h' /arm/ /scripts/ /LICENSE)" "$from/png"
    ln -s "$(headers jpeg-source /src/ /LICENSE.md)" "$from/jpeg"
    ln -s "$(headers webp-source /src/ /sharpyuv/ /COPYING)" "$from/webp"
    ln -s "$(headers freetype-source /include/ /src/ /LICENSE.TXT /docs/FTL.TXT)" "$from/freetype"
    ln -s "$(headers harfbuzz-source /src/ /COPYING)" "$from/harfbuzz"
    ln -s "$(headers icu-source /icu4c/source/common/ /icu4c/source/i18n/ /LICENSE)" "$from/icu"
    ln -s "$(headers skia-settings /third_party/ /LICENSE)" "$from/skia"
    ln -s "$(headers wuffs /release/c/wuffs-v0.3.c /LICENSE)" "$from/wuffs"
    ln -s "$(headers zlib '/*.c' '/*.h' /LICENSE)" "$from/zlib"
    rm -rf "$out.part"
    "$here/below/build.sh" "$out.part" "$1" "$from" >&2 || { rm -rf "$from"; exit 1; }
    rm -rf "$from"
    mv "$out.part" "$out"
  fi
  echo "$out"
}
# Compiles Skia as Chromium does and prints the path of the archive. It takes a minute or more, so the
# result is kept in the cache under a name that has everything it is made from.
skia_archive() {
  local src=$1 want out dir png jpeg webp wuffs inc jobs
  want=$( (cat "$here"/skia/*.* "$here"/skia/third_party/* "$here"/below/*; grep -E '^(skia|png|jpeg|webp|wuffs|freetype|harfbuzz)' "$here/lock.txt"
    declare -f skia_archive skia_file; "$cxx" --version) | sha256 | cut -c1-16)
  out=$cache/libskia-$want.a
  if [ -f "$out" ]; then echo "$out"; return; fi
  png=$(headers png-headers '/png*.h' /scripts/pnglibconf.h.prebuilt /LICENSE)
  jpeg=$(headers jpeg-headers '/src/*.h' /LICENSE.md)
  webp=$(headers webp-headers /src/webp/ /COPYING)
  wuffs=$(headers wuffs /release/c/wuffs-v0.3.c /LICENSE)
  inc="-I$here/skia/third_party -I$png -I$jpeg/src -I$webp/src -I$wuffs/release/c"
  inc="$inc -I$(headers harfbuzz-headers '/src/hb*.h' /COPYING)/src"
  if [ $os = linux ]; then inc="$inc -I$(headers freetype-headers /include/ /LICENSE.TXT /docs/FTL.TXT)/include"; fi
  echo "compile Skia" >&2
  dir=$(mktemp -d)
  jobs=$(getconf _NPROCESSORS_ONLN)
  export cxx here cache dir inc os machine
  export -f skia_file
  # The archive's own copy of Skia is another version, so only the libraries below Skia are taken from it.
  if ! (cd "$src" && grep -E "^(any|$os)\|" "$here/skia/sources.txt" | cut -d'|' -f2 | xargs -P "$jobs" -n 1 bash -c 'skia_file "$1"' _) \
    || ! (mkdir "$dir/below" && cd "$dir/below" && ar t "$2" | grep -E '^(libpng|libjpeg(12|16)?|libwebp(_sse41)?|libfreetype2|libwuffs|libzlib|zlib_[a-z0-9_]+)\.' | xargs ar x "$2"); then
    rm -rf "$dir"
    exit 1
  fi
  # Older ones stay for a while, so changing between branches doesn't compile again.
  # shellcheck disable=SC2012 # The names have no spaces.
  (cd "$cache" && ls -t libskia-*.a 2> /dev/null | tail -n +4 | xargs rm -f)
  (cd "$dir" && ar rc "$out.part" ./*.o below/*.o)
  ranlib "$out.part" 2> /dev/null
  mv "$out.part" "$out"
  rm -rf "$dir"
  echo "$out"
}
skia_file() {
  local more=()
  case $1 in
    *TransformHsw.cc | src/opts/*_ml3.cpp) if [ "$machine" = linux-x86_64 ]; then more=(-march=x86-64-v3); fi ;;
    *TransformSkx.cc | src/opts/*_ml4.cpp) if [ "$machine" = linux-x86_64 ]; then more=(-march=x86-64-v4 -mprefer-vector-width=512); fi ;;
  esac
  if [ "$os" = macos ]; then more+=(-arch arm64); else more+=(-fPIC); fi
  local from=$1 p
  for p in glyphs-linux picture-tiles unpremul blit-row jpeg run-starts edge-marks; do
    if { [ $p = glyphs-linux ] && [ "$os" != linux ]; } || ! grep -q "^+++ b/$1$" "$here/skia/$p.patch"; then continue; fi
    if [ "$from" = "$1" ]; then
      from=$dir/patched/$1
      mkdir -p "$(dirname "$from")"
      cp "$1" "$from"
    fi
    awk -v want="$1" '/^--- a\// { on = $2 == "a/" want } on' "$here/skia/$p.patch" | patch -s "$from"
  done
  # shellcheck disable=SC2086 # `inc` is a list of flags without spaces inside.
  "$cxx" -std=c++20 -O3 -DNDEBUG -w -fno-exceptions -fno-rtti -ffp-contract=off -fno-math-errno -fvisibility=hidden \
    -ffunction-sections -fdata-sections "-ffile-prefix-map=$here=native/deps" "-ffile-prefix-map=$cache=deps" "-ffile-prefix-map=$dir=skia" \
    "${more[@]}" -include "$here/skia/config.h" -I. $inc -c "$from" -o "$dir/$(basename "${1%.*}").o"
}
build_skia() {
  local tmp=$1 src lib angle webp sk more=()
  src=$(headers skia-source /include/ /src/ /modules/skcms/ /LICENSE)
  sk=$(skia_libs "$(unpacked_skia)")
  lib=$(skia_archive "$src" "$sk/libskia.a")
  angle=$(headers angle-headers /include/ /LICENSE)/include
  webp=$(headers webp-headers /src/webp/ /COPYING)/src
  # What draws WebGL, by native/deps/gl/build.sh.
  if [ -n "$(locked gl 3)" ]; then
    gunzip -c "$(file gl)" > "$tmp/angle.o"
  else
    echo "no WebGL: lock.txt has no gl row for $os" >&2
    "$cxx" "${flags[@]}" -c "$here/gl/none.cc" -o "$tmp/angle.o"
  fi
  for file in "$native"/skia/*.cc; do compile "$tmp" "$file" -include "$here/skia/config.h" -isystem "$src" -isystem "$angle" -isystem "$webp"; done
  if [ $os = linux ]; then
    fontconfig_objects "$tmp/fontconfig" "$(headers freetype-headers /include/ /LICENSE.TXT /docs/FTL.TXT)/include"
    more+=("$tmp"/fontconfig/*.o)
  fi
  # Its HarfBuzz leaves out of the fonts in a PDF file what the text doesn't use.
  seal "$native/skia/lib/libnt_sk.a" "$native/skia/nt_sk.h" nt_sk_ "$tmp"/nt_sk*.o "$tmp/angle.o" ${more[@]+"${more[@]}"} "$lib" "$sk/libskshaper.a"
}
build_text() {
  local tmp=$1 sk hb icu symbol section
  sk=$(unpacked_skia)
  hb=$(headers harfbuzz-headers '/src/hb*.h' /COPYING)
  icu=$(headers icu-headers /icu4c/source/common/unicode/ /icu4c/source/i18n/unicode/ /LICENSE)/icu4c/source
  # Skia's build of ICU has no version suffix on its functions.
  compile "$tmp" "$native/text/nt_text.cc" -DU_DISABLE_RENAMING=1 -isystem "$hb/src" -isystem "$icu/common" -isystem "$icu/i18n"
  # An object that has ICU's data comes before the archive, so the whole data stays out.
  "$cxx" "${flags[@]}" "$here/icu/trim.cc" "$(skia_libs "$sk")/libskunicode_icu.a" -o "$tmp/trim"
  "$tmp/trim" > "$tmp/icu.dat"
  if [ $os = macos ]; then symbol=_icudt78_dat section=__TEXT,__const; else symbol=icudt78_dat section=.rodata; fi
  printf '.section %s\n.globl %s\n.p2align 4\n%s:\n.incbin "%s"\n' $section $symbol $symbol "$tmp/icu.dat" > "$tmp/icu.s"
  if [ $os = linux ]; then echo '.section .note.GNU-stack,"",%progbits' >> "$tmp/icu.s"; fi
  "$cxx" ${MACOSX_DEPLOYMENT_TARGET:+-arch arm64} -c "$tmp/icu.s" -o "$tmp/icu.o"
  seal "$native/text/lib/libnt_text.a" "$native/text/nt_text.h" 'nt_hb_|nt_icu_' \
    "$tmp/nt_text.o" "$tmp/icu.o" "$(skia_libs "$sk")/libskshaper.a" "$(skia_libs "$sk")/libskunicode_icu.a"
}

# Fontconfig as Chromium has it, with Expat, except that it reads fonts with FreeType, as Skia does here.
fontconfig_objects() {
  local out=$1 types=$2 src expat settings sum url f
  src=$(headers fontconfig /src/ /fontconfig/ /config-fixups.h /COPYING)
  expat=$(headers expat /expat/lib/ /expat/COPYING)/expat/lib
  settings=$out/settings
  # What fontconfig's build makes, as Chromium keeps it.
  while IFS='|' read -r _ _ sum url; do
    f=$settings/${url##*/third_party/}
    mkdir -p "$(dirname "$f")"
    cp "$(pinned "$sum" "$url")" "$f"
  done < <(grep '^font-settings|' "$here/lock.txt")
  { ls "$src"/src/*.c | grep -vE '/(fcarch|fcfontations|ftglue|fcobjshash\.gperf)\.c$'; ls "$src/src/ftglue.c" "$expat"/{xcs,xmlparse,xmlrole,xmltok,random_dev_urandom,random_getrandom}.c; } \
    | OUT=$out xargs -P "$(getconf _NPROCESSORS_ONLN)" -n 1 bash -c 'clang -O2 -DNDEBUG -w -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections "-ffile-prefix-map=$1=deps" \
        -DHAVE_CONFIG_H -DHAVE_EXPAT_CONFIG_H -DHAVE_GETRANDOM -DXML_STATIC -I"$3" $2 -c "$4" -o "$OUT/fc_$(basename "$4" .c).o"' \
      _ "$cache" "-I$settings/fontconfig/include -I$settings/fontconfig/include/src -I$settings/fontconfig/include/fc-lang -I$settings/fontconfig/include/fc-case -I$settings/fontconfig/include/fc-const -I$settings/fontconfig/include/fc-genericfamily -I$settings/expat/include/expat_config -I$src -I$src/src -I$expat -I$types" "$here/fontconfig"
}

# Compiles BoringSSL's crypto part and prints the path of the archive, which is kept like Skia's.
crypto_archive() {
  local src=$1 want out dir other
  want=$( (grep '^boringssl' "$here/lock.txt"; declare -f crypto_archive crypto_file; "$cxx" --version) | sha256 | cut -c1-16)
  out=$cache/libcrypto-$want.a
  if [ -f "$out" ]; then echo "$out"; return; fi
  echo "compile BoringSSL" >&2
  dir=$(mktemp -d)
  if [ $os = macos ]; then other=linux; else other=apple; fi
  export cxx dir os
  export -f crypto_file
  # Parts of its list. On Linux curl needs its TLS. Assembly for another chip compiles to nothing.
  local parts='bcm|crypto'
  if [ $os = linux ]; then parts+='|ssl'; fi
  if ! (cd "$src" && awk -v parts="^\"($parts)\"" '/^  "[a-z_]+": / { part = $1 } part ~ parts && /"(crypto|ssl|gen|third_party)\/[^"]*\.(cc|S)"/ { gsub(/[ ",]/, ""); print }' gen/sources.json \
    | grep -vE -- "-($other|win)\.S$" | xargs -P "$(getconf _NPROCESSORS_ONLN)" -n 1 bash -c 'crypto_file "$1"' _); then
    rm -rf "$dir"
    exit 1
  fi
  rm -f "$cache"/libcrypto-*.a
  ar rc "$out.part" "$dir"/*.o
  ranlib "$out.part" 2> /dev/null
  mv "$out.part" "$out"
  rm -rf "$dir"
  echo "$out"
}
crypto_file() {
  local more=(-fPIC)
  if [ "$os" = macos ]; then more=(-arch arm64); fi
  case $1 in *.cc) more+=(-std=c++17 -fno-exceptions -fno-rtti) ;; esac
  "$cxx" -O2 -DNDEBUG -DBORINGSSL_IMPLEMENTATION -w -fvisibility=hidden -ffunction-sections -fdata-sections "${more[@]}" -Iinclude -c "$1" -o "$dir/${1//\//_}.o"
}
boringssl() { headers boringssl /include/ /crypto/ /ssl/ /gen/ /third_party/fiat/ /LICENSE; }
build_crypto() {
  local tmp=$1 src lib webp sk
  src=$(boringssl)
  lib=$(crypto_archive "$src")
  compile "$tmp" "$native/crypto/nt_crypto.cc" -isystem "$src/include"
  seal "$native/crypto/lib/libnt_crypto.a" "$native/crypto/nt_crypto.h" nt_crypto_ "$tmp/nt_crypto.o" "$lib"
}

# curl with BoringSSL, nghttp2 for HTTP/2, and zlib. On macOS the system has them.
build_curl() {
  local out=$1/curl curl h2 zlib ssl
  curl=$(headers curl /lib/ /include/ /COPYING)
  h2=$(headers nghttp2 /lib/ /COPYING)/lib
  zlib=$(headers zlib '/*.c' '/*.h' /LICENSE)
  ssl=$(boringssl)/include
  mkdir -p "$out/nghttp2"
  sed 's/@PACKAGE_VERSION@/0/; s/@PACKAGE_VERSION_NUM@/0x014800/' "$h2/includes/nghttp2/nghttp2ver.h.in" > "$out/nghttp2/nghttp2ver.h"
  # Newer versions refuse an answer with a carriage return inside of a header. Chromium takes it, and so does the curl of macOS.
  mkdir "$out/lib"
  # In a header list "priority:" with a tab is the browser's own, which Chromium sends over HTTP/2 only.
  sed 's/^  if(cr && /  if(0 \&\& cr \&\& /
       s/^  else if((x->httpversion >= 20) &&$/  else if(x->httpversion < 20 \&\& !strncmp(orig_data, "priority:\\t", 10)) goto out;\n&/' "$curl/lib/http.c" > "$out/lib/http.c"
  [ "$(grep -cE '^  if\(0 && cr && |"priority:.t"' "$out/lib/http.c")" = 2 ]
  # It lets a server send 64 KB of an answer and then waits for word from here, which costs a round trip for each larger
  # file. Chromium lets it send 6 MB.
  sed 's/^#define H2_STREAM_WINDOW_SIZE_INITIAL  (64 \* 1024)/#define H2_STREAM_WINDOW_SIZE_INITIAL H2_STREAM_WINDOW_SIZE_MAX/
       s/^#define H2_STREAM_WINDOW_SIZE_MAX   (10 \* 1024 \* 1024)/#define H2_STREAM_WINDOW_SIZE_MAX   (6 * 1024 * 1024)/' "$curl/lib/http2.c" > "$out/lib/http2.c"
  [ "$(grep -cE '^#define H2_STREAM_WINDOW_SIZE_(INITIAL H2_STREAM_WINDOW_SIZE_MAX|MAX   \(6 )' "$out/lib/http2.c")" = 3 ]
  # CURLOPT_CONNECT_ONLY with CURLOPT_FRESH_CONNECT makes a connection for whoever needs one next. curl has no way to do
  # that: it keeps what CONNECT_ONLY made for the one who asked, and closes it with that handle.
  sed 's/^  conn->bits.connect_only = (bool)data->set.connect_only;/  conn->bits.connect_only = data->set.connect_only \&\& !data->set.reuse_fresh;/' "$curl/lib/url.c" > "$out/lib/url.c"
  grep -q 'connect_only && !data->set.reuse_fresh' "$out/lib/url.c"
  sed 's/^      if(conn)$/      if(conn \&\& conn->bits.connect_only)/' "$curl/lib/multi.c" > "$out/lib/multi.c"
  [ "$(grep -c '^      if(conn && conn->bits.connect_only)' "$out/lib/multi.c")" = 1 ]
  # On such a one the server's session tickets still wait to be read. To curl any input means that it can't be used.
  sed 's/^    if(healthy && input_pending && !CONN_INUSE(conn) &&$/    if(healthy \&\& input_pending \&\& !CONN_INUSE(conn) \&\& !nt_has_only_tickets(admin, conn) \&\&/
       s/^static bool cpool_conn_too_old(/bool nt_has_only_tickets(struct Curl_easy *data, struct connectdata *conn);\n&/' "$curl/lib/conncache.c" > "$out/lib/conncache.c"
  [ "$(grep -c 'nt_has_only_tickets' "$out/lib/conncache.c")" = 2 ]
  # As in Chromium, a later connection to a server with TLS 1.2 begins with the ticket of the first, and a request goes out
  # before that server's last word where BoringSSL finds it safe. Each saves a round trip.
  sed 's/^  ctx_options = SSL_OP_ALL | SSL_OP_NO_TICKET | /  ctx_options = SSL_OP_ALL | /
       s/^  SSL_CTX_set_mode(octx->ssl_ctx, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);/  SSL_CTX_set_mode(octx->ssl_ctx, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER | SSL_MODE_ENABLE_FALSE_START);/' "$curl/lib/vtls/openssl.c" > "$out/lib/openssl.c"
  [ "$(grep -cE '^  ctx_options = SSL_OP_ALL \| SSL_OP_NO_COMP|SSL_MODE_ENABLE_FALSE_START' "$out/lib/openssl.c")" = 2 ]
  { find "$curl/lib" -name '*.c' ! -path "$curl/lib/http.c" ! -path "$curl/lib/http2.c" ! -path "$curl/lib/url.c" ! -path "$curl/lib/multi.c" ! -path "$curl/lib/conncache.c" ! -path "$curl/lib/vtls/openssl.c"; ls "$out/lib"/*.c "$h2"/*.c "$zlib"/{adler32,crc32,inffast,inflate,inftrees,zutil}.c "$native/tls/nt_curl_find.c" "$here/curl/tickets.c"; } \
    | OUT=$out xargs -P "$(getconf _NPROCESSORS_ONLN)" -n 8 bash -c 'for f in "${@:4}"; do
        name=$(basename "$(dirname "$f")")_$(basename "$f" .c)
        clang -O2 -DNDEBUG -w -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections "-ffile-prefix-map=$1=deps" "-ffile-prefix-map=$2=native" \
          -D_GNU_SOURCE -DHAVE_CONFIG_H -DBUILDING_LIBCURL -DCURL_STATICLIB -DNGHTTP2_STATICLIB -DHAVE_TIME_H -DHAVE_CLOCK_GETTIME -DHAVE_DECL_CLOCK_MONOTONIC=1 \
          -I"$2/deps/curl" -I"$OUT" $3 -c "$f" -o "$OUT/$name.o" || exit 255
      done' _ "$cache" "$native" "-I$curl/include -I$curl/lib -I$h2/includes -I$h2 -I$zlib -I$ssl"
}

build_tls() {
  local tmp=$1 br zstd src header=$native/tls/nt_unpack.h objects=() more=(-fPIC)
  if [ "$os" = macos ]; then more=(-arch arm64); fi
  br=$(headers brotli /c/common/ /c/dec/ /c/include/ /LICENSE)/c
  zstd=$(headers zstd /lib/ /LICENSE)/lib
  for src in "$br"/common/*.c "$br"/dec/*.c "$zstd"/common/*.c "$zstd"/decompress/*.c; do
    objects+=("$tmp/$(basename "$(dirname "$src")")_$(basename "$src" .c).o")
    clang -O3 -DNDEBUG -DZSTD_DISABLE_ASM=1 -DZSTD_STRIP_ERROR_STRINGS=1 -DZSTD_LEGACY_SUPPORT=0 -DZSTD_TRACE=0 -w -fvisibility=hidden -ffunction-sections -fdata-sections \
      "${more[@]}" -I"$br/include" -I"$br" -c "$src" -o "${objects[${#objects[@]}-1]}"
  done
  if [ "$os" = linux ]; then
    build_curl "$tmp"
    cat "$header" "$native/tls/nt_curl_find.h" > "$tmp/both.h"
    header=$tmp/both.h
    objects+=("$tmp"/curl/*.o "$(crypto_archive "$(boringssl)")")
    # Chromium's zlib unpacks with vector instructions where the processor has them, about twice as fast as the original.
    src=$(skia_libs "$(unpacked_skia)")/libskia.a
    mkdir "$tmp/zlib"
    (cd "$tmp/zlib" && ar t "$src" | grep -E '^(libzlib|zlib_[a-z0-9_]+)\.' | xargs ar x "$src")
    objects+=("$tmp"/zlib/*.o)
  fi
  compile "$tmp" "$native/tls/nt_unpack.cc" -isystem "$br/include" -isystem "$zstd"
  seal "$native/tls/lib/libnt_unpack.a" "$header" nt_unpack_ "$tmp/nt_unpack.o" "${objects[@]}"
}

# Debian 11's glibc, from what Chromium builds with, so that the Linux program starts on systems from 2021 on.
build_libc() {
  local to=$native/libc/lib
  mkdir -p "$to"
  tar xJf "$(file sysroot)" -C "$1"
  find "$1" \( -name 'Scrt1.o' -o -name 'crt[in].o' -o -name libc_nonshared.a -o -name 'libc.so.6' -o -name 'libm.so.6' -o -name 'libmvec.so.1' \
    -o -name 'libpthread.so.0' -o -name 'libdl.so.2' -o -name 'ld-linux-*.so.*' \) -path "*$(uname -m)-linux-gnu*" -exec cp -Lf {} "$to" \;
  clang -O2 -Wall -Wextra -Werror -c "$native/libc/newer.c" -o "$to/newer.o"
}

if [ $# = 0 ]; then
  set -- v8 skia text crypto tls
  if [ $os = linux ]; then set -- "$@" libc; fi
fi
for lib in "$@"; do
  case $lib in v8|skia|text|crypto|tls|libc) ;; *) echo "native/deps: no library named $lib" >&2; exit 2 ;; esac
  stamp=$native/$lib/lib/stamp
  want=$( (cat "$here/lock.txt" "$here/build.sh" "$here"/temporal/Cargo.* "$here"/below/* "$here"/icu/* "$here/gl/none.cc" "$here"/curl/* "$here"/fontconfig/* "$here"/skia/*.* "$here"/skia/third_party/* "$native/$lib"/*.[ch]* "$native/skia/nt_sk.h"; "$cxx" --version) | sha256 | cut -d' ' -f1)
  if [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$want" ]; then echo "$lib: up to date"; continue; fi
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
  build_$lib "$work"
  rm -rf "$work"
  echo "$want" > "$stamp"
  echo "$lib: built"
done
