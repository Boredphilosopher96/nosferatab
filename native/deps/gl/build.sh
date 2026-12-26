#!/usr/bin/env bash
# Builds libnt_angle, which draws WebGL as Chromium does without a GPU: ANGLE's OpenGL ES over SwiftShader, a
# Vulkan driver that compiles shaders for the CPU. This is not part of a normal build, which downloads the
# result through native/deps/lock.txt. The browser opens the library when a page first asks for WebGL.
#
# Usage: native/deps/gl/build.sh DIR
#   DIR  where to put about 2 GB of sources and objects. The result is DIR/out. Delete it afterwards.
# Needs Clang, cmake, ninja, curl and python3.
#
# At the next Chromium pin, take `angle_revision` and `swiftshader_revision` from its DEPS, and the versions
# of the headers from there too. Then compare the defines in SwiftShader's BUILD.gn files with those below:
# without SWIFTSHADER_LEGACY_PRECISION or SWIFTSHADER_HIGH_PRECISION_FILTERING many pixels are off by one.
set -euo pipefail
chromium=161.0.8219.4
angle=adb499ff40d19fafd03a2ed73c0d819153e371ee
swiftshader=391ec386e00f0918de2aff8841419bda24cdbf71
pins="
google/angle $angle angle
google/swiftshader $swiftshader swiftshader
KhronosGroup/SPIRV-Headers 7944ae8122329d77f6618b5984bd95335828eb1a spirv-headers
KhronosGroup/SPIRV-Tools f346b96a9d70194ad4e3d563679a9a0a6c7784fe spirv-tools
KhronosGroup/Vulkan-Headers 27673755cc88467e5d201001df7152475275a97f vulkan-headers
GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator 1d8f600fd424278486eade7ed3e877c99f0846b1 vma
abseil/abseil-cpp c8713eceb8a95713b52c067c735ef4dd8cdba460 abseil
zeux/volk d1d31f1adb443dcfcc11123e54e093d9b612fc29 volk
madler/zlib 51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf zlib
"
here=$(cd "$(dirname "$0")" && pwd)
[ $# -eq 1 ] || { sed -n '6,9p' "$0" >&2; exit 2; }
# SwiftShader makes machine code with Subzero, which is small, where it can. It can't for Apple silicon.
case $(uname -s)-$(uname -m) in
  Linux-x86_64) system=linux backend=Subzero suffix=so name=linux-x64 ;;
  Darwin-arm64) system=macos backend=LLVM suffix=dylib name=macos-arm64; export MACOSX_DEPLOYMENT_TARGET=15.0 ;;
  *) echo "native/deps/gl: no build for this system" >&2; exit 2 ;;
esac
cxx=${NT_CXX:-clang++}
mkdir -p "$1"
cd "$1"
dir=$PWD
mkdir -p src made/google out
echo "$pins" | while read -r repository commit folder; do
  if [ -z "$repository" ] || [ -d "src/$folder" ]; then continue; fi
  echo "fetch $repository"
  rm -rf "src/$folder.part"
  mkdir "src/$folder.part"
  curl -fsSL --retry 4 "https://codeload.github.com/$repository/tar.gz/$commit" | tar xz -C "src/$folder.part" --strip-components=1
  mv "src/$folder.part" "src/$folder"
done
mkdir -p src/google
for f in compression_utils_portable.cc compression_utils_portable.h; do
  [ -f "src/google/$f" ] || curl -fsSL --retry 4 -o "src/google/$f" "https://raw.githubusercontent.com/chromium/chromium/$chromium/third_party/zlib/google/$f"
done

# SwiftShader, as one object that shows only how a program finds the driver's functions.
sed -i.bak 's/add_library(vk_swiftshader SHARED/add_library(vk_swiftshader STATIC/' src/swiftshader/src/Vulkan/CMakeLists.txt
# ANGLE's own table of functions has the name vkGetInstanceProcAddr, and what drivers offer beside it is only for
# loaders, with rules of its own.
driver=src/swiftshader/src/Vulkan/libVulkan.cpp
grep -q nt_vulkan_find $driver || echo 'extern "C" __attribute__((visibility("default"))) PFN_vkVoidFunction nt_vulkan_find(VkInstance instance, const char *name) { return vk::GetInstanceProcAddr(vk::Cast(instance), name); }' >> $driver
cmake -G Ninja -S src/swiftshader -B swiftshader -DCMAKE_BUILD_TYPE=Release -DREACTOR_BACKEND=$backend \
  -DCMAKE_C_COMPILER="${cxx%++}" -DCMAKE_CXX_COMPILER="$cxx" \
  -DCMAKE_CXX_FLAGS="-w -ffp-contract=off -fvisibility=hidden -ffunction-sections -fdata-sections -DSWIFTSHADER_LEGACY_PRECISION=true -DSWIFTSHADER_HIGH_PRECISION_FILTERING -DSWIFTSHADER_ZERO_INITIALIZE_DEVICE_MEMORY" \
  -DSWIFTSHADER_BUILD_TESTS=0 -DSWIFTSHADER_BUILD_WSI_XCB=0 -DSWIFTSHADER_BUILD_WSI_WAYLAND=0 -DSWIFTSHADER_WARNINGS_AS_ERRORS=0 > swiftshader.log
ninja -C swiftshader vk_swiftshader >> swiftshader.log || { tail -40 swiftshader.log; exit 1; }
archives=$(find swiftshader -name '*.a')
# shellcheck disable=SC2086 # The names have no spaces.
if [ $system = macos ]; then
  echo _nt_vulkan_find > shown
  "$cxx" -arch arm64 -r -nostdlib -Wl,-u,_nt_vulkan_find -Wl,-exported_symbols_list,shown -o swiftshader.o $archives
else
  ld -r --force-group-allocation --gc-sections -u nt_vulkan_find -o linked.o --start-group $archives --end-group
  objcopy --keep-global-symbol=nt_vulkan_find linked.o swiftshader.o
fi

# ANGLE asks the driver in the same library, not one that it finds on the system.
renderer=src/angle/src/libANGLE/renderer/vulkan/vk_renderer.cpp
if ! grep -q nt_vulkan_find $renderer; then
  python3 - $renderer <<'P'
import re, sys
text = open(sys.argv[1]).read()
text, n = re.subn(r'reinterpret_cast<PFN_vkGetInstanceProcAddr>\(\s*angle::GetLibrarySymbol\(mLibVulkanLibrary, "vkGetInstanceProcAddr"\)\)', "nt_vulkan_find", text)
assert n == 1
text, n = re.subn(r"\nnamespace rx\n", '\nextern "C" PFN_vkVoidFunction nt_vulkan_find(VkInstance instance, const char *name);\nnamespace rx\n', text, count=1)
assert n == 1
open(sys.argv[1], "w").write(text)
P
fi
# On Linux it changes into the library's folder while it looks for drivers, and threads of ours open files meanwhile.
icd=src/angle/src/common/vulkan/vulkan_icd.cpp
sed -i.bak 's/if (mEnableDebugLayers || icd != vk::ICD::Default)/if (mEnableDebugLayers)/' $icd
grep -q 'if (mEnableDebugLayers)$' $icd
cat > made/angle_commit.h <<E2
#define ANGLE_COMMIT_HASH "${angle:0:12}"
#define ANGLE_COMMIT_HASH_SIZE 12
#define ANGLE_COMMIT_DATE ""
#define ANGLE_COMMIT_POSITION 0
E2
printf '#define ANGLE_PROGRAM_VERSION "%s"\n#define ANGLE_PROGRAM_VERSION_HASH_SIZE 12\n' "${angle:0:12}" > made/ANGLEShaderProgramVersion.h
python3 "$here/files.py" "$dir/src/angle" "$dir/src" "$dir/made" $system "$cxx"
ninja -k 0 -f made/build.ninja "$dir/made/objects" > angle.log || { grep -A5 -E 'error|FAILED' angle.log | head -60; exit 1; }

if [ $system = macos ]; then
  echo _nt_angle_find > shown
  "$cxx" -arch arm64 -dynamiclib -Wl,-dead_strip -Wl,-exported_symbols_list,shown -Wl,-install_name,@rpath/libnt_angle.dylib \
    -o "out/libnt_angle.$suffix" @made/objects swiftshader.o -framework CoreFoundation -framework Foundation -framework CoreGraphics \
    -framework IOKit -framework IOSurface -framework Metal -framework QuartzCore -framework AppKit
  strip -x "out/libnt_angle.$suffix"
else
  echo '{ global: nt_angle_find; local: *; };' > shown
  "$cxx" -shared -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,--version-script=shown -Wl,-z,noexecstack -Wl,-z,relro -Wl,-z,now \
    -o "out/libnt_angle.$suffix" @made/objects swiftshader.o -ldl -lpthread
  strip "out/libnt_angle.$suffix"
fi
gzip -9 -c "out/libnt_angle.$suffix" > "out/angle-$name.$suffix.gz"
cp src/angle/LICENSE out/LICENSE.angle
cp src/swiftshader/LICENSE.txt out/LICENSE.swiftshader
ls -l out
