#!/usr/bin/env bash
# Compiles the libraries below Skia for a system that nobody offers them for: libpng, libjpeg-turbo, libwebp, FreeType, zlib,
# Wuffs, HarfBuzz and ICU. Makes the archives that native/deps/build.sh takes from the ready-made package elsewhere, with
# the same files in them and the settings of Skia's third_party/*/BUILD.gn. ICU's data, which is the same everywhere on
# little-endian systems, comes from the package for x86-64.
#
# Usage: native/deps/below/build.sh OUT X64-LIBRARIES SOURCES
#   SOURCES  a folder with png, jpeg, webp, freetype, zlib, wuffs, harfbuzz, icu and skia in it
# NT_CC and NT_CXX name the compilers.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$1 x64=$2 from=$3
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out" "$work/settings" "$work/o"
settings=$work/settings recipes=$work/skia/third_party
# Skia's settings find the sources beside them.
mkdir -p "$recipes/externals"
cp -R "$from"/skia/third_party/{libpng,harfbuzz,freetype2} "$recipes"
ln -s "$from/png" "$recipes/externals/libpng"

cat > "$settings/jconfigint.h" <<'END'
#define BUILD ""
#define HIDDEN __attribute__((visibility("hidden")))
#define INLINE inline __attribute__((always_inline))
#define THREAD_LOCAL __thread
#define PACKAGE_NAME "libjpeg-turbo"
#define VERSION "3.1.0"
#define SIZEOF_SIZE_T 8
#define HAVE_BUILTIN_CTZL
#define FALLTHROUGH __attribute__((fallthrough));
#ifndef BITS_IN_JSAMPLE
#define BITS_IN_JSAMPLE 8
#endif
#undef C_ARITH_CODING_SUPPORTED
#undef D_ARITH_CODING_SUPPORTED
#undef WITH_SIMD
#if BITS_IN_JSAMPLE == 8
#define C_ARITH_CODING_SUPPORTED 1
#define D_ARITH_CODING_SUPPORTED 1
#endif
END
# Skia's callers see 8 bits. The library itself is compiled for 8, 12 and 16, by the flags below.
sed '/BITS_IN_JSAMPLE/d' "$here/../skia/third_party/jconfig.h" > "$settings/jconfig.h"
echo '#define JVERSION "8d"
#define JCOPYRIGHT ""
#define JCOPYRIGHT1 ""
#define JCOPYRIGHT2 ""
#define JCOPYRIGHT_SHORT ""' > "$settings/jversion.h"
# Chromium's zlib has a prefix on every function, and callers count on it.
for name in adler32 adler32_combine adler32_combine64 adler32_z compress compress2 compressBound crc32 crc32_combine crc32_combine64 \
  crc32_combine_gen crc32_combine_gen64 crc32_combine_op crc32_z deflate deflateBound deflateBound_z deflateCopy deflateEnd deflateGetDictionary deflateInit2_ deflateInit_ deflateParams deflatePending deflatePrime \
  deflateReset deflateResetKeep deflateSetDictionary deflateSetHeader deflateTune deflateUsed deflate_copyright compress_z compress2_z compressBound_z uncompress_z uncompress2_z get_crc_table inflate inflateBack inflateBackEnd inflateBackInit_ \
  inflateCodesUsed inflateCopy inflateEnd inflateGetDictionary inflateGetHeader inflateInit2_ inflateInit_ inflateMark inflatePrime inflateReset \
  inflateReset2 inflateResetKeep inflateSetDictionary inflateSync inflateSyncPoint inflateUndermine inflateValidate inflate_fast inflate_table inflate_fixed inflate_copyright uncompress uncompress2 \
  zError zcalloc zcfree zlibCompileFlags zlibVersion z_errmsg _tr_align _tr_flush_bits _tr_flush_block _tr_init _tr_stored_block _tr_tally _dist_code _length_code; do
  echo "#define $name Cr_z_$name"
done > "$settings/prefix.h"

plain="-O2 -DNDEBUG -w -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections -ffp-contract=off -ffile-prefix-map=$from=deps -ffile-prefix-map=$here=deps"
zlib="-include $settings/prefix.h -I$from/zlib"
png="$plain $zlib -DPNG_SET_OPTION_SUPPORTED -I$recipes/libpng -I$from/png"
jpeg="$plain -DNO_GETENV -DNO_PUTENV -DUSE_CLZ_INTRINSIC -I$settings -I$here/../skia/third_party -I$from/jpeg/src -I$from/jpeg"
webp="$plain -DWEBP_SWAP_16BIT_CSP -I$from/webp"
freetype="$plain -DFT2_BUILD_LIBRARY -DFT_CONFIG_MODULES_H=<freetype-android/freetype/config/ftmodule.h> -DFT_CONFIG_OPTIONS_H=<freetype-android/freetype/config/ftoption.h> \
  -DFT_CONFIG_OPTION_USE_ZLIB -DFT_CONFIG_OPTION_SVG -I$recipes/freetype2/include -I$recipes/freetype2/include/freetype-android -I$from/freetype/include"
harfbuzz="$plain -std=c++20 -fno-exceptions -fno-rtti -fno-threadsafe-statics -DHAVE_OT -DHAVE_CONFIG_OVERRIDE_H -DHB_NO_FALLBACK_SHAPE -DHB_NO_WIN1256 -I$recipes/harfbuzz -I$from/harfbuzz/src"
icu="$plain -std=c++20 -DU_COMMON_IMPLEMENTATION -DU_I18N_IMPLEMENTATION -DU_STATIC_IMPLEMENTATION -DU_ENABLE_DYLOAD=0 -DU_DISABLE_RENAMING=1 -DU_USING_ICU_NAMESPACE=0 -D_XOPEN_SOURCE=0 \
  -I$from/icu/icu4c/source/common -I$from/icu/icu4c/source/i18n"

# One line for each object: archive, object, source, flags.
one() { # archive, library, name of the source without its ending, folder, flags
  local source
  source=$(find "$4/" -name "$3.c" -o -name "$3.cc" -o -name "$3.cpp" | grep -vE '/(tests?|tools|examples|contrib|fuzzing)/' | sort | head -1 || true)
  [ -n "$source" ] || { echo "below: no source for $2.$3" >&2; exit 1; }
  echo "$1|$2.$3.o|$source|$5"
}
list() {
  local object library name
  for object in $(ar t "$x64/libskia.a" | grep -E '^(libpng|libjpeg(12|16)?|libwebp(_sse41)?|libfreetype2|libwuffs)\.'); do
    object=${object%.o} library=${object%%.*} name=${object#*.}
    case $library.$name in
      libpng.filter_sse2* | libpng.intel_*) ;;
      libpng.*) one libskia.a $library "$name" "$from/png" "$png" ;;
      libjpeg.*) one libskia.a $library "$name" "$from/jpeg/src" "$jpeg -DBITS_IN_JSAMPLE=8" ;;
      libjpeg12.*) one libskia.a $library "$name" "$from/jpeg/src" "$jpeg -DBITS_IN_JSAMPLE=12" ;;
      libjpeg16.*) one libskia.a $library "$name" "$from/jpeg/src" "$jpeg -DBITS_IN_JSAMPLE=16" ;;
      libwebp*) one libskia.a $library "$name" "$from/webp" "$webp" ;;
      libfreetype2.*) one libskia.a $library "$name" "$from/freetype/src" "$freetype" ;;
      libwuffs.*) one libskia.a $library "$name" "$from/wuffs/release/c" "$plain -DWUFFS_IMPLEMENTATION" ;;
    esac
  done
  case $("$cc" -dumpmachine) in aarch64*) for name in arm_init filter_neon_intrinsics palette_neon_intrinsics; do one libskia.a libpng $name "$from/png/arm" "$png"; done ;; esac
  for name in adler32 compress crc32 deflate infback inffast inflate inftrees trees uncompr zutil; do one libskia.a libzlib $name "$from/zlib" "$plain $zlib"; done
  for object in $(ar t "$x64/libskshaper.a" | grep '^libharfbuzz\.' | grep -v hb-zlib); do
    object=${object%.o}
    one libskshaper.a libharfbuzz "${object#*.}" "$from/harfbuzz/src" "$harfbuzz"
  done
  for object in $(ar t "$x64/libskunicode_icu.a" | grep '^libicu\.' | grep -v icudtl_dat); do
    object=${object%.o}
    one libskunicode_icu.a libicu "${object#*.}" "$from/icu/icu4c/source" "$icu"
  done
}
cc=${NT_CC:-clang} cxx=${NT_CXX:-clang++}
export cc cxx work
list > "$work/list"
# shellcheck disable=SC2016 # The inner shell expands these.
xargs -P "$(getconf _NPROCESSORS_ONLN)" -d '\n' -n 1 bash -c '
  IFS="|" read -r archive object source flags <<< "$1"
  case $source in *.c) compiler=$cc ;; *) compiler=$cxx ;; esac
  mkdir -p "$work/o/$archive"
  $compiler $flags -c "$source" -o "$work/o/$archive/$object" || { echo "below: $object" >&2; exit 255; }' _ < "$work/list"

mkdir "$work/data"
(cd "$work/data" && ar x "$x64/libskunicode_icu.a" libicu.icudtl_dat.o && "${NT_OBJCOPY:-$(clang -print-prog-name=llvm-objcopy)}" -O binary --only-section=.rodata libicu.icudtl_dat.o icu.dat)
printf '.section .rodata\n.globl icudt78_dat\n.p2align 4\nicudt78_dat:\n.incbin "%s"\n.section .note.GNU-stack,"",%%progbits\n' "$work/data/icu.dat" > "$work/data/icu.s"
$cc -c "$work/data/icu.s" -o "$work/o/libskunicode_icu.a/libicu.icudtl_dat.o"
for archive in "$work"/o/*; do
  rm -f "$out/$(basename "$archive")"
  (cd "$archive" && ar rcs "$out/$(basename "$archive")" ./*.o)
done
