# Performance comparison

Against headless Chromium and Lightpanda, on the same machine, doing the same work. Only Apple silicon numbers count; Linux
is for working on the suites. Whole Playwright suites are timed in [loop](loop/README.md), SVG chart libraries in
[charts](charts/README.md).

```sh
node harness/perf/perf.mjs --browsers chrome,lightpanda,nosferatab --browser out/nosferatab
node harness/perf/perf.mjs --only campfire,many --runs 9      # some suites
harness/perf/run-mac.sh                                       # all of it, for the numbers we quote
harness/perf/race.sh out/nosferatab                           # in rounds, on a Mac that is busy or on battery
harness/perf/floor/run.sh                                     # what V8 and system fonts cost by themselves
node harness/perf/react.mjs chrome lightpanda ours=out/nosferatab   # a React table of 10,000 rows; --memory too
node harness/perf/video.mjs --browser out/nosferatab          # screencast latency, start and memory
```

| Suite | What happens |
|---|---|
| `ready` | Start until the CDP port accepts a connection |
| `oneshot` | Start, load a scripted page, print its DOM, exit |
| `screenshot` | Start, load, write a 1280x720 PNG (not Lightpanda) |
| `campfire` | Lightpanda's published test: a shop page with two requests, 100 times, each in a new context |
| `crawl` | Lightpanda's published crawl of 939 pages, from a local copy |
| `many`, `cards` | Memory with 0, 1, 10 and 50 pages open, scripted or static |
| `update` | Change a class on 1,000 elements, then read a box or take a screenshot |
| `steps` | Connect, open, navigate, evaluate, click, read a style, close, each timed alone |
| `video` | Change the page until the screencast frame that shows it arrives |
| `dom` | Build, walk, select and parse 20,000 rows in the page |
| `styles` | Styles read and written by scripts, microseconds per call |

**The floor.** `--browsers none` starts `null-browser.mjs`, which answers every command at once: what client, sockets and
server take, which no browser can remove. `floor/pages.cc` does the same for V8's memory per page.

## Fairness

- Lightpanda draws only text, so it is never compared on pixels. It skips images by default; Chromium loads them.
- Chromium is `chrome-headless-shell` with the harness's flags; full Chrome is slower and larger.
- Every page comes from a local server answering from memory, so Lightpanda's published (internet) crawl times don't compare.
- Memory is physical footprint on macOS and proportional set size on Linux, summed over all processes.
- A suite waits for the page's own data, not only the load event.
- Versions are pinned by checksum in `versions.json` and `../chromium.json`. Lightpanda's telemetry is off.

## Did a change make us slower?

CI runner times can't tell; instruction counts repeat, mostly within 0.5%. `cost.mjs` counts them against
`expected-cost.json`. Linux and valgrind, about 2 minutes on 4 cores:

```sh
tools/build.sh                                                        # the counts are for this build
node harness/perf/cost.mjs --browser out/nosferatab                   # fails when something costs too much more
node harness/perf/cost.mjs --browser out/nosferatab --update          # writes the file
node harness/perf/cost.mjs --browser out/nosferatab --only page --raw # one group, every count
node harness/perf/cost.mjs --base old/nosferatab --head out/nosferatab  # report only; --max-growth 5 fails
node harness/perf/load-cost.mjs out/nosferatab --limit 32             # one shop-page load over CDP
```

| Group | Cases | Limit |
|---|---|---|
| `capture` | `nosferatab capture` of four pages, start to exit | 3% |
| `page` | Over CDP: open, shop, 5,000 rows, 50 selectors, `innerHTML` | 3% |
| | 100 times `evaluate` | 6% |
| `react` | Hover a chart and scroll a table of the [dashboard](dashboard), with screenshots | 6% |

- **When it fails** it names each case with both counts. If the cost is worth it, `--update`, commit, and say why in the PR.
- **When a case improves** past its limit it asks for `--update`, so a later change can't take the gain away unseen.
  `--update` leaves cases that moved under 1%.
- All threads count, until idle for 0.4 s, so deferred work isn't a gain. Garbage is collected before each step. Each
  program runs on one processor, which makes counts equal on 2 and 4 cores. Median of 3; one over its limit runs 4 more.
- React cases count their lowest run, since V8 adds 6% about every third run.
- Each hover and each turn of the wheel is counted by itself, and again if V8 collected meanwhile. V8 does that by the
  clock, so on a slow machine it fell into the count: 787 million instructions instead of 447.
- It counts work, not waiting: locks, slow disks and cache misses don't show.
- If the React page's npm packages can't install, a line starting `SKIPPED` says so.
