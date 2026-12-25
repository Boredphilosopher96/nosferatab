# Third-party notices

- `third_party/blink/`: data files from Chromium, BSD 3-Clause, see `third_party/blink/LICENSE`.
  `engine/base/names.blood` and `engine/css/{prop,kw,prop_table}.blood` are generated from them.
- `engine/text/unicode_data.blood` is generated from ICU 78 and the Unicode Character Database
  (Unicode License v3, https://www.unicode.org/license.txt) and from Chromium's emoji list (BSD
  3-Clause, see `third_party/blink/LICENSE`). The break tables in `engine/text/breaks.blood` come
  from Chromium's `text_break_iterator.cc`, under the same BSD license.
- `third_party/wpt/`: test data from web-platform-tests, BSD 3-Clause, see `third_party/wpt/LICENSE.md`.
  `engine/html/entities.blood` is generated from it.
- `third_party/html5lib-tests/`: test data from html5lib-tests, MIT, see
  `third_party/html5lib-tests/LICENSE`.
  `engine/base/names.blood` and `engine/css/{prop,kw,prop_table}.blood` are generated from them.
- The native libraries that the program links, such as V8 and Skia: see `native/deps/LICENSES.md`.
