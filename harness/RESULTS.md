# How much of the harness matches Chromium

Each row is one run of every case against `main`. A case matches fully when its layout, picture and computed styles all
match. "Unreported" counts the cases that are wrong although the browser named no gap that explains it. Linux runs allow
each color channel to differ by 2 of 255, because Skia blends slightly differently from one CPU to another. macOS runs
allow nothing.

"Styles" compares only the properties that the browser reports. In every row up to 2026-12-26 00:17 that is 156 of Chromium's 480, and after that all 480.

| Date (UTC) | Commit | Platform | Cases | Layout | Picture | Styles | Full match | Unreported |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2026-12-25 22:46 | 2f56b98 | linux-x64 | 104 | 35 (34%) | 30 (29%) | 48 (46%) | 27 (26%) | 19 |
| 2026-12-25 22:49 | 2f56b98 | macos-27-arm64 | 104 | 34 (33%) | 28 (27%) | | 25 (24%) | |
| 2026-12-25 23:01 | ce91048 | linux-x64 | 104 | 50 (48%) | 34 (33%) | 51 (49%) | 29 (28%) | 30 |
| 2026-12-25 23:26 | f6a4978 | macos-27-arm64 | 104 | 49 (47%) | 32 (31%) | 49 (47%) | 25 (24%) | 33 |
| 2026-12-25 23:31 | cee05b3 | linux-x64 | 104 | 56 (54%) | 39 (38%) | 73 (70%) | 37 (36%) | 25 |
| 2026-12-25 23:44 | d0f81c2 | linux-x64 | 104 | 59 (57%) | 47 (45%) | 77 (74%) | 42 (40%) | 24 |
| 2026-12-26 00:17 | 2f78f53 | linux-x64 | 104 | 62 (60%) | 49 (47%) | 80 (77%) | 44 (42%) | 22 |
| 2026-12-26 00:55 | 9eebade | linux-x64 | 104 | 67 (64%) | 55 (53%) | 81 (78%) | 51 (49%) | 21 |
