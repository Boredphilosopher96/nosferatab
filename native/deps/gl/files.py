"""Writes the ninja file for ANGLE's part of the library: files.py ANGLE OTHERS OUT linux|macos COMPILER

ANGLE's own build needs gn and a checkout of a part of Chromium. Its lists of files are plain enough to read
here, and few settings differ from what a compiler does by itself. Only the Vulkan backend is built, and a
display without windows.
"""
import os
import re
import sys

angle, others, out, system, compiler = sys.argv[1:]
mac = system == "macos"
true = {"true", "is_mac", "is_apple"} if mac else {"true", "is_linux"}
true.add("angle_use_vulkan_null_display")

TOKEN = re.compile(
    r"\s*(?:(else\s+if|if)\s*\(((?:[^()]|\([^()]*\))*)\)\s*\{"
    r"|(else)\s*\{"
    r"|(?:declare_args|template|assert|import)\s*\((?:[^()]|\([^()]*\))*\)\s*(\{)?"
    r"|(\})"
    r'|(\w+)\s*(\+?=)\s*((?:\w+\s*\+\s*)?\[[^\]]*\]|"[^"]*"|[^\n]+))'
)


def holds(condition):
    words = condition.replace("&&", " and ").replace("||", " or ").replace("!", " not ")
    names = {name: name in true for name in re.findall(r"[a-z_]\w*", words)}
    return bool(eval(words, {"__builtins__": {}}, names))


def lists(path):
    """The lists of a .gni file, for this system."""
    text = re.sub(r"#.*", "", open(os.path.join(angle, path)).read())
    found, stack, taken, at = {}, [], False, 0
    while text[at:].strip():
        m = TOKEN.match(text, at)
        if not m:
            at = text.find("\n", at + 1)
            if at < 0:
                break
            continue
        at = m.end()
        if m[1]:
            yes = all(stack) and holds(m[2]) and (m[1] == "if" or not taken)
            taken = yes or (m[1] != "if" and taken)
            stack.append(yes)
        elif m[3]:
            stack.append(all(stack) and not taken)
        elif m[4]:
            stack.append(False)
        elif m[5]:
            stack.pop()
        elif m[6] and all(stack):
            name, how, value = m[6], m[7], m[8].strip()
            first = re.match(r"\w+", value)
            files = found.get(first[0], []) if first else []
            files = files + re.findall(r'"([^"]+)"', value)
            found[name] = (found.get(name, []) if how == "+=" else []) + files
    return found


gles, translator, vulkan = lists("src/libGLESv2.gni"), lists("src/compiler.gni"), "src/libANGLE/renderer/vulkan/"
files = []
for name in (
    "common common_shader_state common_cl image_util gpu_info_util gpu_info_util_vulkan".split()
    + (["gpu_info_util_mac", "mac"] if mac else ["gpu_info_util_linux"])
):
    files += gles[f"libangle_{name}_sources"]
for name in ("xxhash_sources", "libangle_sources", "libglesv2_entry_point_sources", "libglesv2_sources"):
    files += gles[name]
for name in "translator translator_essl_symbol_table translator_glsl_base translator_glsl_and_vulkan_base translator_lib_spirv preprocessor".split():
    files += translator[f"angle_{name}_sources"]
files += [vulkan + f for f in lists(vulkan + "vulkan_backend.gni")["vulkan_backend_sources"] + ["vk_mem_alloc_wrapper.cpp"]]
files += [
    "src/common/angle_version_info.cpp",
    "src/common/spirv/angle_spirv_utils.cpp",
    "src/common/spirv/spirv_instruction_builder_autogen.cpp",
    "src/common/spirv/spirv_instruction_parser_autogen.cpp",
    "src/common/vulkan/vulkan_icd.cpp",
    "src/libANGLE/capture/FrameCapture_mock.cpp",
    "src/libANGLE/capture/serialize_mock.cpp",
]
if not mac:
    files.append("src/common/linux/dma_buf_utils.cpp")
# Windows and GPUs of macOS. They need frameworks that would make every start of the program slower.
apart = ("src/common/apple_platform_utils.mm", "src/gpu_info_util/SystemInfo_macos.mm", vulkan + "mac/")
sources = [f"{angle}/{f}" for f in dict.fromkeys(files) if f.endswith((".cpp", ".cc", ".c", ".mm")) and not f.startswith(apart)]
sources += [f"{others}/abseil/absl/{f}.cc" for f in "container/internal/raw_hash_set hash/internal/hash hash/internal/city base/internal/raw_logging base/throw_delegate numeric/int128".split()]
sources += [f"{others}/zlib/{f}.c" for f in "adler32 compress crc32 deflate infback inffast inflate inftrees trees uncompr zutil".split()]
sources += [f"{others}/google/compression_utils_portable.cc", f"{others}/volk/volk.c", os.path.join(os.path.dirname(os.path.abspath(__file__)), "rest.cc")]
missing = [f for f in sources if not os.path.exists(f)]
if missing:
    sys.exit("files.py: not there: " + " ".join(missing))

defines = """
ANGLE_ENABLE_VULKAN ANGLE_ENABLE_SWIFTSHADER ANGLE_USE_VULKAN_NULL_DISPLAY ANGLE_SHARED_LIBVULKAN=1 VK_NO_PROTOTYPES
ANGLE_ENABLE_SHARE_CONTEXT_LOCK=1 ANGLE_ENABLE_CONTEXT_MUTEX=1 ANGLE_OUTSIDE_WEBKIT ANGLE_ENABLE_CRC_FOR_PIPELINE_CACHE
ANGLE_USE_CUSTOM_VULKAN_OUTSIDE_RENDER_PASS_CMD_BUFFERS=1 ANGLE_USE_CUSTOM_VULKAN_RENDER_PASS_CMD_BUFFERS=1
ANGLE_VULKAN_API_PERF_COUNTERS_MODE=0 ANGLE_VMA_VERSION=3003000 ANGLE_STATIC=1 LIBANGLE_IMPLEMENTATION NDEBUG
ANGLE_USE_ABSEIL ANGLE_CAPTURE_ENABLED=0 GL_GLES_PROTOTYPES=1 EGL_EGL_PROTOTYPES=1 GL_GLEXT_PROTOTYPES EGL_EGLEXT_PROTOTYPES
EGL_NO_X11
""".split() + ([] if mac else ["ANGLE_IS_LINUX"])
# Strings would come from the C++ library's own functions, whose memory rest.cc can't count.
defines += ["'_LIBCPP_EXTERN_TEMPLATE(...)='" if mac else "_GLIBCXX_EXTERN_TEMPLATE=0"]
for name in ("ANGLE_VK_SWIFTSHADER_ICD_JSON", "ANGLE_VK_LAYERS_DIR", "ANGLE_VK_MOCK_ICD_JSON"):
    defines.append(name + '=\\"\\"')
for name in ("EGL_LIBRARY_NAME", "GLESV2_LIBRARY_NAME", "DISPATCH_LIBRARY"):
    defines.append(f'ANGLE_{name}=\\"none\\"')
folders = [f"{angle}/{d}" for d in ("include", "src", "src/common/third_party/base", "src/common/base", "src/common/third_party/xxhash/src")]
folders += [out] + [f"{others}/{d}" for d in "vulkan-headers/include vma/include spirv-headers/include spirv-tools/include abseil zlib google volk".split()]

with open(f"{out}/build.ninja", "w") as n:
    # As in Chromium, nothing is fused into one rounding.
    flags = ["-O2", "-w", "-ffp-contract=off", "-fvisibility=hidden", "-ffunction-sections", "-fdata-sections", "-arch arm64" if mac else "-fPIC"]
    flags += [f"-D{d}" for d in defines] + [f"-I{d}" for d in folders]
    print("flags =", " ".join(flags), file=n)
    for rule, start in (("cc", compiler.replace("++", "")), ("cxx", f"{compiler} -std=c++20 -fno-exceptions -fno-rtti")):
        print(f"rule {rule}\n  command = {start} $flags -c $in -o $out\n  description = $in", file=n)
    objects = []
    for f in sources:
        objects.append(f"{out}/{len(objects)}.o")
        print(f"build {objects[-1]}: {'cc' if f.endswith('.c') else 'cxx'} {f}", file=n)
    print(f"rule list\n  command = cat $out.rsp > $out\n  rspfile = $out.rsp\n  rspfile_content = $in_newline\nbuild {out}/objects: list {' '.join(objects)}", file=n)
