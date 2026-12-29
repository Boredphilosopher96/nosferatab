#!/usr/bin/env bash
# Builds what draws WebGL as Chromium does without a GPU: ANGLE's OpenGL ES over SwiftShader, a Vulkan driver that
# compiles shaders for the CPU. This is not part of a normal build, which downloads the result through
# native/deps/lock.txt. The result is one object with one visible function, nt_angle_find. It is a part of the
# program instead of a library beside it, so that the program's signature vouches for it. Its constructors
# don't run when the program starts: rest.cc calls them when a page first asks for WebGL.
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
# SwiftShader makes machine code with Subzero, which is small, where it can. It can't for ARM.
case $(uname -s)-$(uname -m) in
  Linux-x86_64) system=linux backend=Subzero name=linux-x64 ;;
  Linux-aarch64) system=linux backend=LLVM name=linux-arm64 ;;
  Darwin-arm64) system=macos backend=LLVM name=macos-arm64; export MACOSX_DEPLOYMENT_TARGET=15.0 ;;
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

# What pages make is in memory from operator new, which rest.cc has, and from these three files.
for f in angle/src/common/MemoryBuffer.cpp angle/src/common/aligned_memory.cpp swiftshader/src/System/Memory.cpp; do
  grep -q nt_gl_malloc src/$f && continue
  sed -i.bak -E 's/([^a-z_])malloc\(/\1nt_gl_malloc(/; s/([^a-z_])free\(/\1nt_gl_free(/; s/posix_memalign\(&/nt_gl_memalign(\&/' src/$f
  { echo '#include <cstddef>'; echo 'void *nt_gl_malloc(size_t); void nt_gl_free(void *); int nt_gl_memalign(void **, size_t, size_t);'; cat src/$f; } > src/$f.new
  mv src/$f.new src/$f
done

# SwiftShader, as one object that shows only how a program finds the driver's functions.
sed -i.bak 's/add_library(vk_swiftshader SHARED/add_library(vk_swiftshader STATIC/' src/swiftshader/src/Vulkan/CMakeLists.txt
# ANGLE's own table of functions has the name vkGetInstanceProcAddr, and what drivers offer beside it is only for
# loaders, with rules of its own.
driver=src/swiftshader/src/Vulkan/libVulkan.cpp
grep -q nt_vulkan_find $driver || echo 'extern "C" __attribute__((visibility("default"))) PFN_vkVoidFunction nt_vulkan_find(VkInstance instance, const char *name) { return vk::GetInstanceProcAddr(vk::Cast(instance), name); }' >> $driver
# Windows on the screen need frameworks that would make every start of the program slower.
sed -i.bak -E '/^ +MetalSurface\.(mm|hpp)$/d' src/swiftshader/src/WSI/CMakeLists.txt
sed -i.bak -E '/VK_USE_PLATFORM_(MACOS_MVK|METAL_EXT)"/d' src/swiftshader/CMakeLists.txt
# The C++ library's own functions take memory that rest.cc can't count, and ours would let go of it. macOS has that library
# only as a file of its own, so there its templates are compiled here. files.py does the same for ANGLE.
templates=
if [ $system = macos ]; then templates="'-D_LIBCPP_EXTERN_TEMPLATE(...)='"; fi
cmake -G Ninja -S src/swiftshader -B swiftshader -DCMAKE_BUILD_TYPE=Release -DREACTOR_BACKEND=$backend \
  -DCMAKE_C_COMPILER="${cxx%++}" -DCMAKE_CXX_COMPILER="$cxx" \
  -DCMAKE_CXX_FLAGS="-w -ffp-contract=off -fvisibility=hidden -ffunction-sections -fdata-sections -DSWIFTSHADER_LEGACY_PRECISION=true -DSWIFTSHADER_HIGH_PRECISION_FILTERING -DSWIFTSHADER_ZERO_INITIALIZE_DEVICE_MEMORY $templates" \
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

object=angle-$name.o
if [ $system = macos ]; then
  echo _nt_angle_find > shown
  "$cxx" -arch arm64 -r -nostdlib -Wl,-u,_nt_angle_find -Wl,-exported_symbols_list,shown -o "$object" @made/objects swiftshader.o
  strip -S "$object"
  python3 "$here/constructors.py" "$object"
else
  echo 'SECTIONS { nt_gl_constructors : { nt_gl_first = .; KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array)) nt_gl_last = .; } }' > sections
  # With the C++ library, since the count of memory in rest.cc needs all of it.
  ld -r --force-group-allocation --gc-sections -u nt_angle_find -T sections -o linked.o \
    --start-group @made/objects swiftshader.o "$("$cxx" -print-file-name=libstdc++.a)" --end-group
  python3 "$here/unique.py" linked.o
  # SwiftShader has assembly that says nothing about the stack, and then programs get one that can hold code.
  objcopy --remove-section .note.GNU-stack --add-section .note.GNU-stack=/dev/null --strip-debug --keep-global-symbol=nt_angle_find linked.o "$object"
  strip --strip-unneeded "$object"
fi
gzip -9 -c "$object" > "out/$object.gz"
cp src/angle/LICENSE out/LICENSE.angle
cp src/swiftshader/LICENSE.txt out/LICENSE.swiftshader
ls -l out
