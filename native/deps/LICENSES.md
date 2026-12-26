# Licenses of the native libraries

`native/deps/build.sh` downloads these and links them into the program. The versions are pinned in
`lock.txt`. The program carries the texts behind the links: `nosferatab licenses` prints
them. When a part or its version changes here, change the list in `tools/gen-licenses.py` and run it with `--fetch`. All of them allow use in a
program under the MIT license.

| Part | Where it comes from | License |
|---|---|---|
| V8 15.8 | [rusty_v8](https://github.com/denoland/rusty_v8/blob/v158.1.0/LICENSE) archive | [BSD 3-Clause](https://github.com/v8/v8/blob/15.8.62/LICENSE); the archive's bindings are MIT |
| In that archive: Abseil, Highway, simdutf, fast_float, dragonbox | V8's `third_party` | Apache 2.0, MIT or Boost 1.0, at the choice each one gives |
| In that archive: PartitionAlloc, FP16, rapidhash, SipHash, utf8-decoder, inspector_protocol, LLVM libc | Chromium and V8's `third_party` | BSD, MIT, CC0 or Apache 2.0 with LLVM exception |
| In that archive: libc++ and libc++abi | LLVM | [Apache 2.0 with LLVM exception](https://github.com/llvm/llvm-project/blob/main/LICENSE.TXT) |
| In that archive: ICU 78 and its data, of which `icu_data.c` drops the parts nobody reads | Unicode | [Unicode License v3](https://www.unicode.org/license.txt) |
| temporal_capi 0.2.3 and temporal_rs | [boa-dev/temporal](https://github.com/boa-dev/temporal) | MIT or Apache 2.0 |
| Crates below them: icu_calendar, zerovec, zoneinfo64 and others of ICU4X | [ICU4X](https://github.com/unicode-org/icu4x) | Unicode License v3 |
| Crates below them: calendrical_calculations | ICU4X | Apache 2.0 |
| Crates below them: libm, core_maths, num-traits, diplomat-runtime, smallvec and others | crates.io, see `temporal/Cargo.lock` | MIT, or MIT or Apache 2.0 |
| Skia m158 | [skia-builder](https://github.com/olilarkin/skia-builder) archive | [BSD 3-Clause](https://github.com/google/skia/blob/main/LICENSE) |
| In that archive: libpng, zlib | Skia's `third_party` | PNG Reference Library License, zlib |
| In that archive: libjpeg-turbo | Skia's `third_party` | IJG, BSD 3-Clause and zlib. This software is based in part on the work of the Independent JPEG Group |
| In that archive: libwebp | Skia's `third_party` | BSD 3-Clause |
| In that archive: Wuffs | Skia's `third_party` | Apache 2.0 or MIT |
| In that archive: FreeType, on Linux | Skia's `third_party` | FreeType License. Portions of this software are copyright The FreeType Project, all rights reserved |
| HarfBuzz 13.1 | skia-builder archive | [Old MIT](https://github.com/harfbuzz/harfbuzz/blob/main/COPYING) |
| ICU 78.2, which reads the data of V8's ICU | skia-builder archive | Unicode License v3 |
| libcurl | The operating system's own copy | [curl license](https://curl.se/docs/copyright.html) |
