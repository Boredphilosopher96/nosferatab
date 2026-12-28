# Third-party notices

`nosferatab licenses` prints the full texts for everything that is in the program. After a change here or in
`third_party/blink/PORTED.md`, run `tools/gen-licenses.py`.

- `third_party/blink/`: data files from Chromium. `html.css` and `quirks.css` are under the GNU Library
  General Public License, version 2 or later, see `third_party/blink/LICENSE.LGPL-2`, and so are
  `engine/style/ua_css.blood` and `engine/style/ua_tables.blood`, which are generated from them. The others
  are under BSD licenses, see `third_party/blink/LICENSE` and the top of each file.
  `engine/base/names.blood`, `engine/css/{prop,kw,prop_table}.blood` and
  `engine/inspect/ax_roles.blood` are generated from those.
- Many files of the engine follow files of Chromium, most of them of its engine Blink. Our comments name
  the originals. [PORTED.md](third_party/blink/PORTED.md) lists them all with their licenses and copyright
  holders. Most are under BSD licenses. 156 of the originals, which 205 of our files name, are under the LGPL
  instead. Where a part of our code is a translation of one of those, that part is under the original's license
  and not under MIT.
- `third_party/wpt/`: test data from web-platform-tests, BSD 3-Clause, see `third_party/wpt/LICENSE.md`.
  `engine/html/entities.blood` is generated from it.
- `third_party/html5lib-tests/`: test data from html5lib-tests, MIT, see
  `third_party/html5lib-tests/LICENSE`.
- `third_party/frameworks/`: production builds of React and Vue for tests, MIT, see
  `third_party/frameworks/LICENSE.react` and `LICENSE.vue`.
- `engine/text/unicode_data.blood` and `engine/text/case_data.blood` are generated from ICU 78 and the Unicode Character Database
  (Unicode License v3, https://www.unicode.org/license.txt) and from Chromium's emoji list (BSD
  3-Clause, see `third_party/blink/LICENSE`). The cases in
  `engine/text/segment_cases.blood` come from Chromium's `script_run_iterator_test.cc` and
  `symbols_iterator_test.cc`, under the same BSD license.
- `engine/text/breaks.blood` is ported from Blink's `text_break_iterator.cc`, with its table for
  `word-break: break-all`. Lars Knoll, Apple Inc., Torch Mobile Inc. and Google Inc. hold the copyright, and its
  license is the LGPL, version 2 or later, see `third_party/blink/LICENSE.LGPL-2`.
- `engine/text/cases.blood` ports two functions of ICU's `ucase.cpp` and `ustrcase.cpp` (Unicode License v3).
- `engine/svg/walker.blood` and a few functions in `engine/paint/`, `engine/svg/` and `engine/css/color_space.blood`
  follow Skia, as their comments say (BSD 3-Clause, https://skia.googlesource.com/skia/+/main/LICENSE).
- `engine/text/segment.blood` follows the emoji grammar of google/emoji-segmenter (Apache License 2.0,
  https://www.apache.org/licenses/LICENSE-2.0).
- `engine/brotli/tables.blood` is generated from google/brotli, and `engine/text/woff.blood` follows
  google/woff2 (both MIT, https://opensource.org/license/mit).
- `engine/text/woff_tests.blood` has three glyphs of the Inter typeface, SIL Open Font License 1.1
  (https://openfontlicense.org).
- `engine/net/suffixes.blood` is generated from the Public Suffix List (Mozilla Public License 2.0,
  https://mozilla.org/MPL/2.0/) as Chromium has it.
- `examples/app/src/fonts/` has OpenMono by Anomaly, and `docs/assets/fonts/` has Anton by the Anton Project Authors, from
  which the name in the README is drawn. Both are under the SIL Open Font License 1.1, whose text is beside them. Neither is in the program.
- The native libraries that the program links, such as V8 and Skia: see `native/deps/LICENSES.md`.
