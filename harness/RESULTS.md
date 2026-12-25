# How much of the harness matches Chromium

Each row is one run of every case against `main`. A case matches fully when its layout, picture and computed styles all
match. Linux runs allow each color channel to differ by 2 of 255, because Skia blends slightly differently from one CPU to
another. macOS runs allow nothing.

| Date (UTC) | Commit | Platform | Cases | Layout | Picture | Styles | Full match |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
