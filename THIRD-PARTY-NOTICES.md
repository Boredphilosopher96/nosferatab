# Third-party notices

- `third_party/blink/`: data files from Chromium, BSD 3-Clause, see `third_party/blink/LICENSE`.
  `engine/base/names.blood`, `engine/css/{prop,kw,prop_table}.blood` and
  `engine/inspect/ax_roles.blood` are generated from them.
- `third_party/wpt/`: test data from web-platform-tests, BSD 3-Clause, see `third_party/wpt/LICENSE.md`.
  `engine/html/entities.blood` is generated from it.
- `third_party/html5lib-tests/`: test data from html5lib-tests, MIT, see
  `third_party/html5lib-tests/LICENSE`.
- `engine/text/unicode_data.blood` is generated from ICU 78 and the Unicode Character Database
  (Unicode License v3, https://www.unicode.org/license.txt) and from Chromium's emoji list (BSD
  3-Clause, see `third_party/blink/LICENSE`). The break tables in `engine/text/breaks.blood` and the
  cases in `engine/text/segment_cases.blood` come from Chromium's `text_break_iterator.cc`,
  `script_run_iterator_test.cc` and `symbols_iterator_test.cc`, under the same BSD license.
- `engine/text/segment.blood` follows the emoji grammar of google/emoji-segmenter (Apache License 2.0,
  https://www.apache.org/licenses/LICENSE-2.0).
- `engine/brotli/tables.blood` is generated from google/brotli, and `engine/text/woff.blood` follows
  google/woff2 (both MIT, https://opensource.org/license/mit).
- `engine/text/woff_tests.blood` has three glyphs of the Inter typeface, SIL Open Font License 1.1
  (https://openfontlicense.org).
- `native/skia/nt_sk_sample.cc` is a port of Skia's legacy image sampler (Copyright 2011 Google Inc.,
  [BSD 3-Clause](https://github.com/google/skia/blob/main/LICENSE)).
- The native libraries that the program links, such as V8 and Skia: see `native/deps/LICENSES.md`.

`nosferatab licenses` prints the full texts for everything that is in the program. They are in
`third_party/licenses/`, and `tools/gen-licenses.py` puts them together.
