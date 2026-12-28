#!/usr/bin/env python3
"""Collects the license texts of everything inside the program into app/licenses_data.blood, which
`nosferatab licenses` prints.

    tools/gen-licenses.py           combines the texts in third_party/licenses/
    tools/gen-licenses.py --fetch   gets those texts anew first, after versions in native/deps changed.
                                    Needs the network, a finished native/deps/build.sh and Blood

Each text stands once in the result, below the list of parts that it covers.
"""
import json
import os
import pathlib
import re
import subprocess
import sys
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEXTS = ROOT / "third_party" / "licenses"
OUT = ROOT / "app" / "licenses_data.blood"
CACHE = pathlib.Path(os.environ.get("NT_DEPS_CACHE", ROOT / "native" / "deps" / "cache"))
BLOOD = pathlib.Path(os.environ.get("BLOOD_HOME", pathlib.Path.home() / ".local" / "blood"))
RAW = "https://raw.githubusercontent.com/"
V8 = "v8/v8/15.8.62/"
CHROMIUM = "chromium/chromium/161.0.8219.4/"
# As in native/deps/gl/build.sh.
ANGLE = "google/angle/adb499ff40d19fafd03a2ed73c0d819153e371ee/"
SWIFTSHADER = "google/swiftshader/391ec386e00f0918de2aff8841419bda24cdbf71/"

# file | parts | where from. "repo:" is this repository, "deps:" the cache of native/deps, "blood:" the
# folder of the compiler, and anything else a path at GitHub. "#A#B" cuts out the lines from the one that
# starts with A up to the one that starts with B. With a "$" after it, it has to be the whole line.
PARTS = [
    ("nosferatab", "Nosferatab", "repo:LICENSE"),
    ("blood", "The Blood standard library and its packages mcp, mcp.stdio, jsonrpc and image", "blood:LICENSE"),
    ("blood-notices", "Works that Blood's standard library and packages build on", "blood:THIRD-PARTY-NOTICES.md"),
    ("chromium", "Chromium: data files and algorithms in the engine; PartitionAlloc and base in the V8 archive", CHROMIUM + "LICENSE"),
    ("blink", "Chromium's data files in third_party/blink", "repo:third_party/blink/LICENSE"),
    ("blink-lgpl", "Blink's style sheets html.css and quirks.css, and the parts of the engine that translate files of Blink under this license: the GNU Library General Public License, version 2 or later (LICENSE.LGPL-2)", "repo:third_party/blink/LICENSE.LGPL-2"),
    ("blink-lgpl-2.1", "The parts of the engine that translate files of Blink under this license: the GNU Lesser General Public License, version 2.1 or later (LICENSE.LGPL-2.1)", "repo:third_party/blink/LICENSE.LGPL-2.1"),
    ("ported", "Which files of the engine follow files of Chromium, and under which licenses those are", "repo:third_party/blink/PORTED.md"),
    ("blink-bsd", "Blink: the parts of the engine that follow its files under BSD licenses", CHROMIUM + "third_party/blink/LICENSE_FOR_ABOUT_CREDITS#(WebKit doesn't#                  GNU LIBRARY GENERAL PUBLIC LICENSE$"),
    ("wpt", "web-platform-tests: the table of HTML entities", "repo:third_party/wpt/LICENSE.md"),
    ("emoji-segmenter", "emoji-segmenter: the emoji grammar", "google/emoji-segmenter/main/LICENSE"),
    ("public-suffix-list", "The Public Suffix List, in source form in engine/net/suffixes.blood of this program's repository", "publicsuffix/list/main/LICENSE"),
    ("brotli", "Brotli: the decoder, and the tables of the one for fonts", "deps:brotli-*/LICENSE"),
    ("zstd", "Zstandard: the decoder", "deps:zstd-*/LICENSE"),
    ("woff2", "WOFF2: the font decoder", "google/woff2/master/LICENSE"),
    ("v8", "V8", "deps:v8-headers-*/LICENSE"),
    ("v8-strongtalk", "V8: the Strongtalk assembler", "deps:v8-headers-*/LICENSE.strongtalk"),
    ("v8-fdlibm", "V8: fdlibm", "deps:v8-headers-*/LICENSE.fdlibm"),
    ("v8-timsort", "V8: Array.prototype.sort, after Python's", V8 + "third_party/v8/builtins/LICENSE"),
    ("v8-codegen", "V8: conversion of half-precision numbers", V8 + "third_party/v8/codegen/LICENSE"),
    ("rusty-v8", "rusty_v8, which builds the V8 archive", "denoland/rusty_v8/v158.1.0/LICENSE"),
    ("inspector-protocol", "V8: inspector_protocol", V8 + "third_party/inspector_protocol/LICENSE"),
    ("utf8-decoder", "V8: utf8-decoder", V8 + "third_party/utf8-decoder/LICENSE"),
    ("siphash", "V8: SipHash", V8 + "third_party/siphash/LICENSE"),
    ("rapidhash", "V8: rapidhash", V8 + "third_party/rapidhash-v8/LICENSE"),
    ("wasm-api", "V8: the WebAssembly C API", V8 + "third_party/wasm-api/LICENSE"),
    ("abseil", "Abseil", "abseil/abseil-cpp/master/LICENSE"),
    ("highway", "Highway", "google/highway/2607d3b5b0113992fe84d3848859eae13b3b52c1/LICENSE#Copyright (c)"),
    ("simdutf", "simdutf", "simdutf/simdutf/master/LICENSE-MIT"),
    ("fast-float", "fast_float", "fastfloat/fast_float/42f254836ee416ffcf2f4e6576260003ac33d48c/LICENSE-MIT"),
    ("dragonbox", "Dragonbox", "jk-jeon/dragonbox/beeeef91cf6fef89a4d4ba5e95d47ca64ccb3a44/LICENSE-Boost"),
    ("fp16", "FP16", V8 + "third_party/fp16/LICENSE"),
    ("libcxx", "libc++", "llvm/llvm-project/main/libcxx/LICENSE.TXT"),
    ("libcxxabi", "libc++abi", "llvm/llvm-project/main/libcxxabi/LICENSE.TXT"),
    ("llvm-libc", "LLVM libc", "llvm/llvm-project/main/libc/LICENSE.TXT"),
    ("icu", "ICU and its data, also for the tables of the engine", "deps:icu-headers-*/LICENSE"),
    ("harfbuzz", "HarfBuzz", "deps:harfbuzz-headers-*/COPYING"),
    ("skia", "Skia", "deps:skia-source-*/LICENSE"),
    ("libpng", "libpng", "deps:png-headers-*/LICENSE"),
    ("zlib", "zlib", "madler/zlib/v1.3.1/LICENSE"),
    ("libjpeg-turbo", "libjpeg-turbo", "deps:jpeg-headers-*/LICENSE.md"),
    ("libjpeg-ijg", "libjpeg-turbo: the parts of the Independent JPEG Group", "libjpeg-turbo/libjpeg-turbo/main/README.ijg#LEGAL ISSUES$#REFERENCES$"),
    ("libwebp", "libwebp", "deps:webp-headers-*/COPYING"),
    ("wuffs", "Wuffs", "google/wuffs/main/LICENSE-MIT"),
    ("freetype", "FreeType, only in the Linux build", "freetype/freetype/264b5fbf5b912b39f98d038bf75d39be0a73f21b/docs/FTL.TXT"),
    ("curl", "curl, only in the Linux build", "deps:curl-*/COPYING"),
    ("nghttp2", "nghttp2, only in the Linux build", "deps:nghttp2-*/COPYING"),
    ("zlib-linux", "zlib in the Linux build, for packed answers of servers", "deps:zlib-*/LICENSE"),
    ("fontconfig", "fontconfig, only in the Linux build", "deps:fontconfig-*/COPYING"),
    ("expat", "Expat, only in the Linux build", "deps:expat-*/expat/COPYING"),
    ("libstdcxx", "libstdc++ and libgcc, only in the Linux build: the exception to the GPL that lets this program carry them", "gcc-mirror/gcc/releases/gcc-13.3.0/COPYING.RUNTIME"),
    ("boringssl", "BoringSSL: keys and ciphers, and TLS in the Linux build, with fiat-crypto", "deps:boringssl-*/LICENSE#                                 Apache License$#Licenses for support code$"),
    ("angle", "ANGLE", "deps:angle-headers-*/LICENSE"),
    ("angle-xxhash", "ANGLE: xxHash", ANGLE + "src/common/third_party/xxhash/src/LICENSE"),
    ("angle-etc-decoder", "ANGLE: the shader that decodes ETC textures", ANGLE + "src/libANGLE/renderer/vulkan/shaders/src/third_party/etc_decoder/LICENSE"),
    ("angle-ffx-spd", "ANGLE: the shader that makes mipmaps, FidelityFX SPD", ANGLE + "src/libANGLE/renderer/vulkan/shaders/src/third_party/ffx_spd/src/LICENSE"),
    ("volk", "volk", "zeux/volk/d1d31f1adb443dcfcc11123e54e093d9b612fc29/LICENSE.md"),
    ("vulkan-memory-allocator", "VulkanMemoryAllocator", "GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/1d8f600fd424278486eade7ed3e877c99f0846b1/LICENSE.txt"),
    ("swiftshader", "SwiftShader, a Vulkan driver for the CPU", SWIFTSHADER + "LICENSE.txt"),
    ("marl", "SwiftShader: Marl", SWIFTSHADER + "third_party/marl/LICENSE"),
    ("astc-encoder", "SwiftShader: the ASTC Encoder's decoder", SWIFTSHADER + "third_party/astc-encoder/LICENSE.txt"),
    ("subzero", "SwiftShader: Subzero, only in the Linux build", SWIFTSHADER + "third_party/subzero/LICENSE.TXT"),
    ("llvm-subzero", "SwiftShader: parts of LLVM for Subzero, only in the Linux build", SWIFTSHADER + "third_party/llvm-subzero/LICENSE.TXT"),
    ("llvm", "SwiftShader: LLVM 10, only in the macOS build", "llvm/llvm-project/llvmorg-10.0.0/llvm/LICENSE.TXT"),
    ("spirv-tools", "SPIRV-Tools and Vulkan-Headers", "KhronosGroup/SPIRV-Tools/f346b96a9d70194ad4e3d563679a9a0a6c7784fe/LICENSE"),
    ("spirv-headers", "SPIRV-Headers", "KhronosGroup/SPIRV-Headers/7944ae8122329d77f6618b5984bd95335828eb1a/LICENSE"),
    ("rust", "The Rust standard library, below temporal_capi", "rust-lang/rust/master/LICENSE-MIT"),
]


def crates():
    """The Rust crates that end up in the program: no build tools and no procedural macros."""
    manifest = ROOT / "native" / "deps" / "temporal" / "Cargo.toml"
    meta = json.loads(subprocess.check_output(["cargo", "metadata", "--locked", "--offline", "--format-version", "1", "--manifest-path", manifest]))
    folders = {(p["name"], p["version"]): pathlib.Path(p["manifest_path"]).parent for p in meta["packages"]}
    tree = subprocess.check_output(["cargo", "tree", "--locked", "--offline", "-e", "normal,no-proc-macro", "--prefix", "none", "--manifest-path", manifest], text=True)
    for line in sorted(set(tree.splitlines())):
        name, version = line.split()[:2]
        if name == "nt_temporal":
            continue
        folder = folders[name, version[1:]]
        # Where a crate offers a choice, this program takes MIT.
        for file in ["LICENSE-MIT", "LICENSE", "LICENSE.txt"]:
            if (folder / file).exists():
                yield f"crate-{name}", (folder / file).read_text()
                break
        else:
            sys.exit(f"gen-licenses: no license in {folder}")


def read(source):
    address, *cut = source.split("#")
    kind, _, path = address.partition(":")
    if kind == "repo":
        text = (ROOT / path).read_text()
    elif kind == "blood":
        text = (BLOOD / path).read_text()
    elif kind == "deps":
        found = list(CACHE.glob(path))
        if len(found) != 1:
            sys.exit(f"gen-licenses: {path} is {len(found)} times in {CACHE}; run native/deps/build.sh")
        text = found[0].read_text()
    else:
        with urllib.request.urlopen(RAW + address) as answer:
            text = answer.read().decode()
    if cut:
        lines = text.splitlines()
        first = next(i for i, line in enumerate(lines) if (line + "$").startswith(cut[0]))
        last = next(i for i, line in enumerate(lines) if i > first and (line + "$").startswith(cut[1])) if len(cut) > 1 else len(lines)
        text = "\n".join(lines[first:last])
    return text


def clean(text):
    lines = [re.sub(r"\s+$", "", line) for line in text.lstrip("\ufeff").replace("\f", "").splitlines()]
    return "\n".join(lines).strip("\n") + "\n"


def without_appendix(text):
    """The Apache License without its advice to authors, which is no part of it and differs by copy."""
    cut = re.search(r"\n\n +APPENDIX: How to apply the Apache License.*limitations under the License\.\s*$", text, re.S)
    return text[: cut.start()] + "\n" if cut and text.count("APPENDIX: How") == 1 and "Copyright (c)" not in cut.group() else text


def fetch():
    TEXTS.mkdir(parents=True, exist_ok=True)
    for old in TEXTS.glob("*.txt"):
        old.unlink()
    for name, _, source in PARTS:
        if source.startswith("repo:"):
            continue
        (TEXTS / f"{name}.txt").write_text(clean(read(source)))
    for name, text in crates():
        (TEXTS / f"{name}.txt").write_text(clean(text))


def combine():
    parts = [(name, title) for name, title, _ in PARTS]
    parts += [(p.stem, f"{p.stem[6:]} (Rust crate)") for p in sorted(TEXTS.glob("crate-*.txt"))]
    known = {name for name, _ in parts}
    for p in TEXTS.glob("*.txt"):
        if p.stem not in known:
            sys.exit(f"gen-licenses: {p} belongs to no part")
    sources = {name: source for name, _, source in PARTS}
    groups = {}
    for name, title in parts:
        # What is in this repository anyway is read there, so that it can't get old here.
        text = clean(read(sources[name])) if sources.get(name, "").startswith("repo:") else (TEXTS / f"{name}.txt").read_text()
        text = without_appendix(text)
        # Texts that differ only in line breaks or in the "s" of "https" are the same.
        groups.setdefault(" ".join(text.replace("https:", "http:").split()), (text, []))[1].append(title)
    out = [
        "/// Made by tools/gen-licenses.py from third_party/licenses/. Don't edit.\n",
        "namespace nosferatab\n\n",
        "/// Each text with the parts that it covers, one per line.\n",
        f"priv const LICENSES: [(str, str); {len(groups)}] = [\n",
    ]
    for text, titles in groups.values():
        if '"#' in text:
            sys.exit("gen-licenses: a text holds the end mark of a string")
        joined = "\n".join(titles)
        out.append(f'(r#"{joined}"#, r#"{text}"#),\n')
    out.append("]\n")
    OUT.write_text("".join(out))
    print(f"{OUT.relative_to(ROOT)}: {len(parts)} parts, {len(groups)} texts, {OUT.stat().st_size} bytes")


if "--fetch" in sys.argv[1:]:
    fetch()
combine()
