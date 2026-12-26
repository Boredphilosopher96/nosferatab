# Performance comparison

Answers one question: where are we against headless Chromium and Lightpanda, on the same machine, doing
the same work?

```sh
node harness/perf/perf.mjs                                    # Chromium and Lightpanda
node harness/perf/perf.mjs --browsers chrome,lightpanda,nosferatab --browser out/nosferatab
node harness/perf/perf.mjs --only campfire,many --runs 9      # some suites
harness/perf/floor/run.sh                                     # what V8 and system fonts cost by themselves
harness/perf/run-mac.sh                                       # all of it, for the numbers we quote
harness/perf/race.sh out/nosferatab                           # in rounds, on a Mac that is busy or on battery
node harness/perf/react.mjs chrome lightpanda ours=out/nosferatab   # a React table of 10,000 rows, with --memory: what it takes
```

What people and agents do with a whole Playwright suite is timed in [loop](loop/README.md): development, a check of a
deployment, and CI.

Only Apple silicon numbers count. Linux is for working on the suites.

## Suites

| Suite | What happens | Compared with |
|---|---|---|
| `ready` | Start until the CDP port accepts a connection | both |
| `oneshot` | One command: start, load a scripted page, print its DOM, exit | both |
| `screenshot` | One command: start, load, write a 1280x720 PNG | Chromium |
| `campfire` | Lightpanda's published test: load a shop page with two requests 100 times, each in a new context | both |
| `crawl` | Lightpanda's published crawl of 939 pages, over 1 and 10 connections, from a local copy | both |
| `many` | Memory with 0, 1, 10 and 50 pages open, 2 seconds after loading | both |
| `cards` | The same memory with a static page: a style sheet and a web font, no script | both |
| `update` | Change a class on an open page of 1,000 elements, then read a box or take a screenshot | both, pixels only Chromium |
| `steps` | Connect, open, navigate, evaluate, click, look up a style and close, each timed alone, median and 95th percentile | both, and the floor |
| `video` | Change the page and wait until the screencast frame that shows it has arrived: `frame` one after another, where both keep to 60 a second, `changeToFrame` after a rest, which is the work itself | Chromium |
| `dom` | Building, walking, selecting and parsing 20,000 rows, and a loop without DOM, timed in the page | both |
| `styles` | Styles read and written by scripts, rules added one by one, whole style sheets; microseconds per call. `--match 'style\.'` picks calls, `--sheets a.css,b.css` adds sheets | both |

`react.mjs` stands apart from the suites. It adds, rerenders, changes, selects, reverses, filters and clears
10,000 rows with production React, and gives React's time and the layout after it apart. In "add all rows",
React's own search for the next sibling takes about 150 ms on an M1 Max in Chromium and in ours alike.
Lightpanda has no layout.

## The floor

`--browsers none` starts `null-browser.mjs`, which answers every command at once and makes the same
requests as the page would. It shows what the test client, the sockets and the web server take, which no
browser can remove. A browser's own time is roughly its figure minus this one. For a page opened, loaded and read in 11
commands, that floor is a large part of Lightpanda's whole time.

`floor/pages.cc` answers the same question for memory: what one more page with script costs V8, by how
many pages share an isolate.

## Fairness

- **Lightpanda does not render a page the way a browser does.** `fetch --dump png` writes text at the
  positions of its own layout, without backgrounds, borders, images or the page's fonts. So it is never
  compared on pixels. It also skips images by default, while Chromium loads them.
- **Chromium is `chrome-headless-shell`**, the lightest build there is, with the harness's flags. Full
  Chrome is slower and larger.
- Every page comes from a local server that answers from memory. Lightpanda's published crawl goes over
  the internet, so its published times are mostly network and don't compare with these. The crawl's pictures
  are replaced by a local one, which Lightpanda doesn't load.
- Memory is physical footprint on macOS and proportional set size on Linux, summed over all processes.
  `privateMB` leaves out shared and file-backed pages on Linux. On macOS both figures are the footprint.
- A suite waits for the page's own data, not only for the load event.
- Versions are pinned by checksum in `versions.json` and `../chromium.json`.
- Lightpanda's telemetry is switched off.

## Video

```sh
node harness/perf/video.mjs --browser out/nosferatab                  # all parts, about 40 seconds
node harness/perf/video.mjs --browser out/nosferatab --only memory    # or latency, start
```

- **Latency:** the time from sending a script that changes a color until the screencast frame that shows
  it has arrived, over `--remote-debugging-pipe`, as JPEG and as PNG. Chromium does the same unless
  `--no-chrome` is given. The `video` suite measures the same as PNG over a socket.
- **Start:** what the first 20 actions of a recording take when they come right after each other, while the
  encoder still starts, and the same without a recording.
- **Memory:** the peak of one process while 5 seconds of page time pass with a change every 40 ms: with
  nothing drawn, after one screenshot, and while recording an MP4 file. Page time is virtual, so `Real ms`
  is what those 5 seconds took. Only macOS records in hardware, so only its figures count.

## SVG charts

[charts](charts/README.md) draws dashboards with Recharts, D3, visx and Highcharts and compares pictures, boxes, time and memory with Chromium.

## Cost on shared machines

**Did a change make us slower?** Times on a CI runner can't tell, but instruction counts repeat, mostly within
0.5%. `cost.mjs` counts them and compares them with `expected-cost.json`. It needs Linux and valgrind, and takes
about 2 minutes on 4 cores:

```sh
tools/build.sh                                                        # the counts are for this build
node harness/perf/cost.mjs --browser out/nosferatab                   # fails when something costs too much more
node harness/perf/cost.mjs --browser out/nosferatab --update          # writes the file, in about 4 minutes
node harness/perf/cost.mjs --browser out/nosferatab --only page --raw # one group, and every single count
node harness/perf/cost.mjs --base old/nosferatab --head out/nosferatab
```

`load-cost.mjs` counts one load of a small shop page over CDP: its style sheet, script, images and two JSON
answers. With a limit it fails, so work that slips into every page can't stay unseen:

```sh
node harness/perf/load-cost.mjs out/nosferatab --limit 32
```

| Group | Cases | Limit |
|---|---|---|
| `capture` | `nosferatab capture` of four pages, from start to exit | 3% |
| `page` | Over CDP: open a page, go to a shop, build 5,000 rows, read them, 50 selectors, `innerHTML` of 2,000 rows | 3% |
| | 100 times `evaluate` | 6% |
| `react` | Hover a chart and scroll a table of the [dashboard](dashboard), each with a screenshot | 6% |

- **When it fails,** it names each case with both counts. Find what costs more. If it is worth it, run `--update`, commit
  the file and say why in the pull request.
- **When a case gets better** by more than its limit, it asks for `--update` too, but doesn't fail. Without that, a later
  change could take the gain away unseen.
- **`--update` leaves a case alone** when it moved by less than 1%, so that changes that cost nothing don't rewrite it.
- **What counts:** all threads of the program, until it has been idle for 0.4 s after the step. So work that
  is only put off isn't a gain. Before each step the page's garbage is collected, or one step would pay for another.
- **Each program runs on one processor,** with as many programs at once as there are processors. Its threads then take
  turns in the same way each time. Without that, reading 5,000 rows varied by 7%, and with it by 0.6%. It also makes the
  counts the same on 2 cores and on 4. Work that only exists with several processors isn't counted.
- **Each case counts as the median of 3 runs.** One that is over its limit runs 4 more times before it fails.
- **Why 6% for some?** V8 collects garbage and compiles when it sees fit, and `serve` has no switch for V8's flags. In
  every third run or so that adds 6% to hovering, so the React cases count as their lowest run. In `evaluate`, two
  threads wake each other more or less often.
- **The React page needs npm packages.** If they can't be installed, a line that starts with `SKIPPED` says so, and the
  rest still counts.
- **It counts work, not waiting.** A lock, a slow disk or a cache miss doesn't show. Only the times above show those.
- **On very slow machines** the React page can fail to load, since the browser stops a script after 15 s. The check says so.

With `--base` and `--head` it compares two programs instead, and only reports. `--max-growth 5` makes it fail.
