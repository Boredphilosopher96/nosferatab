#!/usr/bin/env bash
# Builds V8 as Chrome does, for native/deps/lock.txt. This is not part of a normal build, which
# downloads the result. rusty_v8 has V8's sources and build scripts, but its own libraries lack
# Chrome's profiles, the settings of official builds and typed arrays inside the heap.
#
# Usage: native/deps/v8/build.sh DIR [plain|lto|checks]
#   DIR    where to put about 15 GB of sources and objects. The result is DIR/out.
#          All that is written goes there, Rust's own files included. Delete it afterwards.
#   plain  without Chrome's profile of its C++ code; lto  with link-time optimization (Linux only)
#   checks stops at the first broken assumption inside V8, and knows --verify-heap. Slow, for tests of
#          our patches. The shim needs -DV8_ENABLE_MEMORY_ACCOUNTING_CHECKS with it.
# TARGET=aarch64 builds for Linux on ARM. That works only on x86-64, since Chrome's compiler for Linux runs nowhere else.
# JOBS says how many cores to use, and is all of them by default.
# Needs git, curl, python3 and rustup, and Xcode on a Mac.
#
# At the next Chromium pin, take the rusty_v8 tag with the same milestone and change the block below.
# The profile of the built-in functions belongs to exactly one version of V8. The names of the
# others are in chrome/build/{linux,mac-arm}.pgo.txt at a Chromium tag of the milestone.
set -euo pipefail
rusty_v8=f7258fb721d8c52a96ea366a94f67c17c846fbfe # v158.1.0
v8=15.8.62.23
builtins_sha256=f3bd8a7f4f6422b493fd93bace0a012ea295d0e958b6ade4995a2412485efcab
system_args=
case $(uname -s)-${TARGET:-$(uname -m)} in
  Linux-x86_64)
    name=linux-x64 target=x86_64-unknown-linux-gnu
    profile=chrome-linux-8127-1796666004-d8740757ceca9e3756e940362dcb1878f5de706d-7527408fcb7741f0b1895885bb51078e0626bb99.profdata
    sha256=512d936ea41e2c840b033fdbc135a283cbd1af636e33b7943d55431f43cb27e6 ;;
  Linux-aarch64)
    [ "$(uname -m)" = x86_64 ] || { echo "native/deps/v8: this build needs an x86-64 machine" >&2; exit 2; }
    # Chrome has no profile for this system. The Mac's covers the same code for ARM.
    name=linux-arm64 target=aarch64-unknown-linux-gnu
    profile=chrome-mac-arm-8127-1796679728-c50ab82c3a5b3d7facdd6cfa2f6a5004a9756c00-f6f826c62ed8438d24d9bacf5ff6f5c252ec0d8f.profdata
    sha256=2259d7e24f46a6426c089c94cd651b49b817e6986627cd06ffc0cc88c60b8d88 ;;
  Darwin-arm64)
    name=macos-arm64 target=aarch64-apple-darwin
    profile=chrome-mac-arm-8127-1796679728-c50ab82c3a5b3d7facdd6cfa2f6a5004a9756c00-f6f826c62ed8438d24d9bacf5ff6f5c252ec0d8f.profdata
    sha256=2259d7e24f46a6426c089c94cd651b49b817e6986627cd06ffc0cc88c60b8d88
    # These only change how the build's helper programs are linked. rusty_v8 has no dsymutil.
    system_args="enable_dsyms=false enable_stripping=false" ;;
  *) echo "native/deps/v8: no build for this system" >&2; exit 2 ;;
esac

[ $# -ge 1 ] || { sed -n '6,12p' "$0" >&2; exit 2; }
kind=${2:-}
# Changes of ours to V8, in the order of their names. Each says at its top why it exists.
patches=$(cd "$(dirname "$0")" && pwd)/patches
mkdir -p "$1"
cd "$1"
export RUSTUP_HOME=$PWD/rustup CARGO_HOME=$PWD/cargo TMPDIR=$PWD/tmp
mkdir -p "$TMPDIR"
if [ ! -d src/.git ]; then
  git init -q src
  git -C src remote add origin https://github.com/denoland/rusty_v8
fi
cd src
git fetch -q --depth 1 origin "$rusty_v8"
git checkout -q --force "$rusty_v8"
[ ! -d v8/.git ] && [ ! -f v8/.git ] || { git -C v8 checkout -q --force . && git -C v8 clean -fdq src; }
./tools/clone_submodules.sh
for p in "$patches"/*.patch; do
  [ ! -f "$p" ] || git -C v8 apply --whitespace=nowarn "$p"
done

get() { # path, address in Google's storage, checksum
  [ -f "$1" ] || curl -fsSL --retry 4 -o "$1" "https://storage.googleapis.com/$2"
  echo "$3  $1" | shasum -a 256 -c
}
mkdir -p v8/tools/builtins-pgo/profiles chrome/build
get v8/tools/builtins-pgo/profiles/x64.profile "chromium-v8-builtins-pgo/by-version/$v8/x64.profile" "$builtins_sha256"
touch chrome/build/linux.pgo.txt chrome/build/mac-arm.pgo.txt
use_profile="chrome_pgo_phase=0"
if [ "$kind" = checks ]; then
  system_args+=" dcheck_always_on=true v8_enable_verify_heap=true"
elif [ "$kind" != plain ]; then
  get chrome/build/cc.profdata "chromium-optimization-profiles/pgo_profiles/$profile" "$sha256"
  use_profile='chrome_pgo_phase=2 pgo_data_path="//chrome/build/cc.profdata"'
fi
lto=false
if [ "$kind" = lto ]; then
  lto=true
  # Else the optimizer takes the classes it sees for all there are, and calls V8's own functions where the shim
  # overrides them, as for the text of a script. Rust's files need the units to stay split.
  sed -i.bak -e 's/cflags += \[ "-fwhole-program-vtables" \]/cflags += [ "-fsplit-lto-unit" ]/' \
    -e 's/ldflags += \[ "-fwhole-program-vtables" \]/ldflags += []/' build/config/compiler/BUILD.gn
  if grep '"-fwhole-program-vtables"' build/config/compiler/BUILD.gn; then exit 1; fi
fi

# What Chrome has and rusty_v8 leaves out or changes. Control flow integrity stays off, as it needs
# the whole program.
export V8_FROM_SOURCE=1
export GN_ARGS="is_official_build=true is_cfi=false symbol_level=0 use_thin_lto=$lto $use_profile \
v8_enable_builtins_optimization=true v8_typed_array_max_size_in_heap=64 \
v8_enable_javascript_promise_hooks=false v8_promise_internal_field_count=0 \
v8_array_buffer_internal_field_count=0 v8_array_buffer_view_internal_field_count=0 \
v8_enable_private_mapping_fork_optimization=false v8_use_default_hasher_secret=true $system_args"
# A built-in function that differs from Chrome's has no use for its profile. That would stop the build
# near its end, so let it go on, and say so at the end.
sed -i.bak 's/"--abort-on-bad-builtin-profile-data"/"--warn-about-builtin-profile-data"/' v8/BUILD.gn
grep -q warn-about-builtin-profile-data v8/BUILD.gn
at=target/$target/release
lib=$at/gn_out/obj/librusty_v8.a
rm -f "$lib"
# After the library come Rust bindings, which nobody needs here and which may fail.
cargo build ${JOBS:+-j "$JOBS"} -vv --locked --release --target "$target" --features v8_enable_sandbox > ../build.log 2>&1 || true
if [ ! -f "$lib" ]; then
  grep -vE 'Running|CARGO|\] \[[0-9]+/|cargo:' ../build.log | cut -c1-400 | tail -150 >&2
  exit 1
fi
echo "built-in functions without a profile: $(grep -c 'Rejected profile data' ../build.log || true)"
grep -m 20 'Rejected profile data' ../build.log | cut -c1-120 || true
if [ "$lto" = true ]; then
  # The archive holds bitcode, which only this very linker reads. Turn it into machine code.
  "$at"/clang/bin/ld.lld -r --lto-O2 --thinlto-jobs=all -mllvm -enable-ext-tsp-block-placement=1 --whole-archive "$lib" -o ../v8.o
  rm "$lib"
  ar rcs "$lib" ../v8.o
fi
name=v8-$name${kind:+-$kind}
rm -rf ../out
mkdir ../out
gzip -9c "$lib" > "../out/$name.a.gz"
cp "$at/gn_out/args.gn" "../out/$name.gn"
cd ../out
shasum -a 256 ./*
