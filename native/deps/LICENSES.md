# Licenses of the native libraries

`native/deps/build.sh` downloads these and links them into the program. The versions are pinned in
`lock.txt`. The program carries the texts behind the links, and `nosferatab licenses` prints them. When a part or
its version changes here, change the list in `tools/gen-licenses.py` and run it with `--fetch`. All of them allow
use in a program under the MIT license.

| Part | Where it comes from | License |
|---|---|---|
| V8 15.8 | [rusty_v8](https://github.com/denoland/rusty_v8/blob/v158.1.0/LICENSE) archive | [BSD 3-Clause](https://github.com/v8/v8/blob/15.8.62/LICENSE); the archive's bindings are MIT |
| In that archive: Abseil, Highway, simdutf, fast_float, dragonbox | V8's `third_party` | Apache 2.0, MIT or Boost 1.0, at the choice each one gives |
| In that archive: PartitionAlloc, FP16, rapidhash, SipHash, utf8-decoder, inspector_protocol, LLVM libc | Chromium and V8's `third_party` | BSD, MIT, CC0 or Apache 2.0 with LLVM exception |
| In that archive: `Array.prototype.sort`, after Python's | V8's `third_party/v8/builtins` | Python Software Foundation License 2 |
| In that archive: libc++ and libc++abi | LLVM | [Apache 2.0 with LLVM exception](https://github.com/llvm/llvm-project/blob/main/LICENSE.TXT) |
| In that archive: ICU 78 and its data | Unicode | [Unicode License v3](https://www.unicode.org/license.txt) |
| temporal_capi 0.2.3 and temporal_rs | [boa-dev/temporal](https://github.com/boa-dev/temporal) | MIT or Apache 2.0 |
| Crates below them: icu_calendar, zerovec, zoneinfo64 and others of ICU4X | [ICU4X](https://github.com/unicode-org/icu4x) | Unicode License v3 |
| Crates below them: calendrical_calculations | ICU4X | Apache 2.0 |
| Crates below them: libm, core_maths, num-traits, diplomat-runtime, smallvec and others | crates.io, see `temporal/Cargo.lock` | MIT, or MIT or Apache 2.0 |
| Skia at the commit of Chromium 161 | [google/skia](https://github.com/google/skia), compiled here | [BSD 3-Clause](https://github.com/google/skia/blob/main/LICENSE) |
| skia-builder m158 archive: libpng, zlib | Skia's `third_party` | PNG Reference Library License, zlib |
| In that archive: libjpeg-turbo | Skia's `third_party` | IJG, BSD 3-Clause and zlib. This software is based in part on the work of the Independent JPEG Group |
| In that archive: libwebp | Skia's `third_party` | BSD 3-Clause |
| In that archive: Wuffs | Skia's `third_party` | Apache 2.0 or MIT |
| In that archive: FreeType, on Linux | Skia's `third_party` | FreeType License. Portions of this software are copyright The FreeType Project, all rights reserved |
| HarfBuzz 13.1 | skia-builder archive | [Old MIT](https://github.com/harfbuzz/harfbuzz/blob/main/COPYING) |
| ICU 78.2 and its data | skia-builder archive | Unicode License v3 |
| BoringSSL at the commit of Chromium 161, with its TLS part only on Linux | [google/boringssl](https://github.com/google/boringssl), compiled here | [Apache 2.0](https://github.com/google/boringssl/blob/main/LICENSE) |
| In it: fiat-crypto | [mit-plv/fiat-crypto](https://github.com/mit-plv/fiat-crypto) | Apache 2.0, MIT or BSD 1-Clause |
| Brotli's decoder at the commit of Chromium 161 | [google/brotli](https://github.com/google/brotli), compiled here | [MIT](https://github.com/google/brotli/blob/master/LICENSE) |
| Zstandard's decoder at the commit of Chromium 161 | [facebook/zstd](https://github.com/facebook/zstd), compiled here | [BSD 3-Clause](https://github.com/facebook/zstd/blob/dev/LICENSE) |
| ANGLE at the commit of Chromium 161, for WebGL | [google/angle](https://github.com/google/angle), built by `gl/build.sh` | [BSD 3-Clause](https://github.com/google/angle/blob/main/LICENSE) |
| SwiftShader at the commit of Chromium 161, with Marl | [google/swiftshader](https://github.com/google/swiftshader) | [Apache 2.0](https://github.com/google/swiftshader/blob/master/LICENSE.txt) |
| In it: Subzero on Linux, LLVM 10 on macOS | SwiftShader's `third_party` | University of Illinois/NCSA; Apache 2.0 with LLVM exception |
| In it: the decoder of the ASTC Encoder | SwiftShader's `third_party` | Apache 2.0 |
| In both: SPIRV-Tools, SPIRV-Headers, Vulkan-Headers | [Khronos](https://github.com/KhronosGroup) | Apache 2.0 and MIT |
| In ANGLE: volk, VulkanMemoryAllocator, zlib, Abseil | GitHub, see `gl/build.sh` | MIT, MIT, zlib, Apache 2.0 |
| In ANGLE: xxHash, and the shaders for ETC textures and mipmaps | ANGLE's `third_party` | BSD 2-Clause, MIT, MIT |
| On macOS: libcurl | The operating system's own copy | [curl license](https://curl.se/docs/copyright.html) |
| On Linux: curl 8.24 | [curl/curl](https://github.com/curl/curl), compiled here | [curl license](https://curl.se/docs/copyright.html) |
| On Linux: nghttp2 1.72 | [nghttp2/nghttp2](https://github.com/nghttp2/nghttp2), compiled here | [MIT](https://github.com/nghttp2/nghttp2/blob/master/COPYING) |
| On Linux: zlib 1.4 | [madler/zlib](https://github.com/madler/zlib), compiled here | zlib |
| On Linux: fontconfig at the commit of Chromium 161 | [fontconfig/fontconfig](https://github.com/fontconfig/fontconfig), compiled here | HPND, MIT and others that are as free |
| On Linux: Expat at the commit of Chromium 161 | [libexpat/libexpat](https://github.com/libexpat/libexpat), compiled here | MIT |
| On Linux: libstdc++ and libgcc | The compiler of the machine that builds the program | GPL 3 with the GCC Runtime Library Exception, which lets a program carry them under its own license |
