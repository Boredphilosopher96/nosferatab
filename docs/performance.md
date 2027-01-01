# Performance

Goals, figures, where the speed comes from, every cache, and how to measure.

**Goal:** in everything an agent does (load, act, look, record), twice as fast as the faster of Lightpanda and Chromium,
with the same picture and no more memory. Matching the faster one is the minimum. A benchmark that misses is a bug or is
explained here. What counts is latency of the *next* frame and the cost of *one more* page, not throughput.

## Figures in the README

Nosferatab 0.1.6, as published, against the pinned Chromium 161 on 30 and 31 December 2026. One Linux x86-64 machine with
4 cores and 16 GB, both browsers in turn, one suite at a time. Each figure is the middle run, with the lowest and highest in
brackets. The website shows some of them too (`site/web/index.html`).

| Time, s | Runs | Chromium | Nosferatab | Share |
|---|---:|---:|---:|---:|
| A Playwright suite as CI runs it, 27 tests, 4 workers | 10 | 10.6 (10.4 to 12.7) | 6.0 (5.8 to 6.2) | 57% |
| The same on one CPU, 1 worker | 5 | 23.4 (23.2 to 23.6) | 9.3 (9.3 to 9.5) | 40% |
| Base UI, 16,354 tests in Vitest's browser mode | 5 | 172 (166 to 176) | 111 (100 to 129) | 65% |
| React Flow, 184 tests | 3 | 68 (67 to 69) | 27 (26 to 27) | 39% |
| The same on one CPU | 3 | 189 (187 to 203) | 51 (50 to 54) | 27% |
| Grafana, 34 tests, 3 workers | 3 | 147 (129 to 147) | 71 (70 to 76) | 48% |
| The same on one CPU | 2 | 556 (545 to 566) | 236 (234 to 239) | 43% |
| Grafana, all 753 tests | 1 | 2,163 | 1,306 | 60% |
| Actual, 263 tests | 3 | 831 (824 to 875) | 353 (352 to 358) | 42% |
| tldraw, 478 tests | 4 | 335 (314 to 372) | 227 (225 to 250) | 68% |
| Superset, 126 tests | 3 | 445 (438 to 473) | 396 (382 to 419) | 89% |
| Lexical, 638 tests | 5, ours 3 | 393 (384 to 435) | 358 (344 to 359) | 91% |

| Peak memory, MB | Chromium | Nosferatab | Share |
|---|---:|---:|---:|
| An agent's session | 294 to 362 | 47 to 55 | 15 to 19% |
| An app developed with Vite | 336 | 142 | 42% |
| The CI suite, 4 workers | 554 (539 to 585) | 260 (244 to 284) | 47% |
| Base UI | 1,844 (1,760 to 2,112) | 648 (639 to 662) | 35% |
| React Flow | 417 (413 to 419) | 198 (191 to 202) | 47% |
| Grafana, 34 tests | 1,922 (1,895 to 1,928) | 984 (884 to 1,025) | 51% |
| Actual | 1,819 (1,817 to 1,919) | 1,143 (1,094 to 1,167) | 63% |
| tldraw | 2,490 (2,447 to 2,505) | 823 (798 to 873) | 33% |
| Superset | 1,555 (1,552 to 1,579) | 1,075 (1,030 to 1,082) | 69% |
| Lexical | 667 (663 to 685) | 433 (431 to 434) | 65% |

- **The gain depends on the suite.** Playwright, the app's server and the app's own JavaScript take the same time in any
  browser, so a suite made mostly of those, like Superset's or Lexical's, gains less.
- **Tests that pass in Chromium and failed here:** 34 of Lexical's, each time, because of the editing keys on Linux (fixed in 0.1.7); 3 of
  Grafana's 753 each time and 6 more once; 1 of React Flow's in 139 of 150 repeats; 1 of tldraw's each time.
- **Slower than Chromium:** a script that sets all computed styles of 1,200 elements as inline styles, 2.2 s against 0.5 s (fixed in 0.1.7).
- **One CPU** means Playwright, the app's server and the browser share one core (`taskset -c 0`).
- **Memory** is the peak proportional set size, summed over all of the browser's processes.

The CI suite and the Vite loop come from `harness/perf/loop`; its [README](../harness/perf/loop/README.md) has the commands.

## Where the speed comes from

**Round trips and setup, not the engine.** A seven-step CDP session takes 7.1 ms with Lightpanda and still 2.2 ms against a
server that answers every command at once, so half of Lightpanda leaves 1.4 ms. Hence: a blank page is kept ready (opening
is 3.2 of those 7.1 ms); one native command replaces many round trips of 0.1 ms each; garbage collection and refills happen
while idle.

**Steps Chromium takes that we skip.** Blink lays out a changed element in 0.014 ms, but an agent waits 17 to 33 ms for the
picture: the next 60 Hz frame, passing it between processes, copying and compressing it.

| Chromium does | We do |
|---|---|
| Waits for a frame tick | Draws when asked |
| Hands pixels from process to process | Rasters and encodes in the process that has the page |
| Compresses the whole picture each time | Keeps compressed bands and redoes the changed ones |
| Holds a full frame, tiles and their copies | Holds one band per raster thread, freed after the picture |
| Starts five processes before the first page | Starts one, and V8 only when a page has script |

**Memory comes from sharing V8.** Fifty small scripted pages cost V8 110 MB with an isolate each, 83 MB with compressed
pointers, 26 MB with eight pages per isolate and a collection after loading.

**Where we can't win.** V8 is the same code in Chromium and Lightpanda, so a page's own JavaScript time and heap are equal
(a plain loop: 38 ms in all three). Our memory advantage shrinks as the page's heap grows: 15x smaller than Chromium with
no extra heap per page, 4x at 10 MB, 1.8x at 40 MB. V8 and one small scripted page take at least 5.3 MB. DOM work in
Chromium is already 2 to 7 times faster than Lightpanda; matching it is the goal.

## Targets

From the M1 Max baseline of 2026-12-25 ([all runs](../harness/perf/results/2026-12-25-m1-max.md)). Lightpanda draws only
text, so we never compare pictures with it.

| What | Chromium | Lightpanda | Our goal |
|---|---|---|---|
| Launch to a screenshot on disk, blank page | 230 ms | cannot | 23 ms |
| Launch, load a scripted page, print its DOM, exit | 235 ms | 26.7 ms | 13 ms |
| Load a scripted page in a new context, 11 commands | 74 ms | 3.2 to 4.0 ms | 2.0 ms (floor 1.7) |
| Seven-step session over CDP | 65 ms | 7.1 ms | 3.6 ms (floor 2.2) |
| Change to the video frame that shows it | 16.6 ms | cannot | 2.5 ms |
| Change a class and take a screenshot, 1,000 elements | 50 ms | cannot | 5 ms |
| Memory, one scripted page | 67 MB | 11.6 MB | 8 MB |
| Memory, 50 pages | 1,974 MB | 136 MB | 68 MB |
| Build, walk, select, parse 20,000 rows in the page | 37 ms | 119 ms | 37 ms |

Per stage, for 1,000 elements, load / change a class: parse 0.3 ms; style 0.5 / 0.02; layout 0.7 / 0.03; paint 0.2 /
0.05; raster 1280x720 on four threads 0.8 / 0.3; PNG 0.7 / 0.3; sum 3.3 / 0.8 ms. An element costs 220 bytes (node 32,
text 24, style 4, layout 100, display list 40, other 20). Each package tests its share. A target that proves wrong is
changed here with the measurement that showed it.

## Work put off

- **V8 interfaces are built when a script first names one**: 2.4 ms and 5.8 MB, against 4.9 ms and 11.1 MB with all on the
  global object.
- **The first system font** (5.8 ms) loads on its own thread, only when a page uses one.
- **A new context sets up nothing.** Web APIs written in JavaScript are stand-ins until used (`Late` in
  `engine/script/js.blood`). A 0.5 MB snapshot of a new context, made by `tools/build.sh`, already holds a `div`, a style
  and a click used once, because V8 sorts a class's methods on first use.
- **Answers don't wait** for the hover check after a click, up to 0.5 ms (`Realm.put_off_check`).
- **Loads don't wait.** A document is parsed up to its first script before it has a script world (`Page.begin_ahead`);
  `load` doesn't wait for layout once web fonts arrived (`Page.lay_out_owed`).
- **A live view doesn't look for nothing.** Playwright's traces and videos take pictures while the page is built. After a
  look that found no difference the next waits a frame's time, and a driver that keeps a picture back while it goes on
  to the next gets no more until it lets go (`agent/driver/cast.blood`).

## What one step costs on a heavy app

A React dashboard with 5,000 rows, a virtual table and canvas charts (`harness/perf/dashboard`): act, wait two animation
frames as Playwright does, take a screenshot. Linux x64, median, ms:

| Step | Before | Now | Chromium | What it was |
|---|---|---|---|---|
| Load until ready | 390 | 250 | 280 | V8 compiled the 2.7 MB bundle again for each `Error` a framework made |
| Hover a chart | 34 | 10 | 150 | Two ticks of a 60 Hz display nobody looks at |
| Scroll the table | 33 | 15 | 134 | The same, plus a full garbage collection after every pause |

None was a slow loop. Look for work nobody needs before making work faster. What removed the waiting, and where it must
not apply:

- **Thorough collection waits for 30 s of silence**, not 2 s, since it forgets what V8 learned about the code. Costs memory
  during short pauses (1,300 MB at most against 300; Chromium 1,650).
- **The modules of a bundle are compiled with it**, on a thread or on the page's (`nt_bundle_hints`). One by one, as each
  first runs, they take five times as long. For 4 MB that costs 15 to 20 ms where none of them run, pays from about 15% on,
  and saves 80 if all do. Not for a script alone in its page that doesn't start its modules (`starts_modules`).
- **Scripts behind one that blocks the parser** go to the threads as soon as they arrive (`Page.take_early_scripts`), not
  when the parser reaches them: 8 files of 500 kB load in 46 ms, not 83.
- **A page waits for the thread that compiles its next script only if that has begun**, or if the script is a bundle that
  starts its own modules.
- **An early collection** (`kPile` in `native/v8/nt_v8.cc`): V8 alone lets the heap grow to four times what was alive. 0.25 s
  after as much garbage as live data has piled up, a full one begins beside the page, once for each load and every 5 s at
  most. An agent's session with 100,000 rows peaks at 750 MB, not 1,090. Without the wait React still held the old rows in
  half of all runs; without the limit 20 live updates of 50,000 rows took a fifth longer. Not with one
  processor, and not with more than 256 MB alive, where marking costs more than it frees.
- **Frames without a wait** (`Timeline.hurry`): for 8 frames after a command the page clock jumps to the next frame. The
  page still sees 16.7 ms frames. Not while a request is open or something moves in a recording; a timer that came early
  waits for the system clock between driver steps (`Realm.take_timers`). A page whose scripts draw for more than 30 frames
  in a row gets one per input after that (`SHORT_FRAMES`): a 5 s transition was 2 s in before a test could interrupt it.
  With 8 frames in place of 30, Actual's tests took 11% longer.
- **The same for pages that run their own tests** (`LONE_FRAMES` in timers.blood): in Vitest's browser mode no driver sends
  commands, and a page of Base UI's tests waited 6 of 26 s for frames. Once a driver has been silent for 1 s, up to 60
  frames in a row come at once; what draws for longer keeps the display's pace. Only in documents with
  `__vitest_browser_runner__`: a Playwright test measures time outside of the page, and must not find the page ahead. Not
  with a worker, an open request or a recording.
- **Known files with the page** (`engine/net/ahead.blood`): scripts, sheets and fonts an address needed last time are
  requested with the page. Off with a driver answering requests, a disabled cache, a service worker or a profile;
  `--no-early-requests` turns it off, and the row "Files that can't change" below as well.
- **Short timers without a wait** (`HEAD_START` in timers.blood): from page start to first input the clock skips timers,
  300 ms in all, because Playwright's polling just misses React's lazy parts. Not after input, within 15 ms of a command, or
  with a request, worker, frame or recorded motion.
- **Questions that wait here** (`agent/driver/looks.blood`): an assertion not yet true is kept by the driver and answered
  once true or after 400 ms, instead of Playwright polling at 20, 50, 100, 100, then 500 ms. Recognized by the function's
  text; unknown ones answer as before. `kept-steps.spec.ts` in harness/playwright fails when a new Playwright isn't recognized.
- **Traces that pass over what they saw** (`agent/driver/tracing.blood`): Playwright's snapshot script walks the whole document
  three times for each action. Recognized by its text, it asks one thing of each part and skips those without a change: 0.3
  instead of 4 ms on 6,800 nodes. The snapshots stay the same, which `trace.spec.ts` in harness/playwright checks.
- **Thin LTO**: Blood inlines nothing across files without `--lto thin`, which saves 14 to 23% of instructions. `--pgo`
  adds nothing.

**Reads from JavaScript.** A call into the engine costs about 90 ns, mostly the crossing, so C++ answers simple getters
(`className`, `id`, `tagName`, `getAttribute`, list indexing) from the engine's columns directly: 10 to 30 ns, at or below
Chromium. Calls without an answer, such as `addEventListener`, wait in the shim and cross together.

**Prototypes stay sorted** (`fasten` in nt_v8.cc). When a member written in JavaScript loads, it takes the place of its
stand-in, and V8 then kept all of `Element.prototype` as a table for good: every `tagName` or `shadowRoot` on the page went
from 15 to 60 to 140 ns. Asking for `ariaLabelledByElements` or `animate` once was enough, and Playwright's outline does.

## Pages from far away

Over a real network round trips count, not work. Measured with two network namespaces joined by a delay, a new browser for
each load, median of 5, ms, 40 ms round trip. What each case was missing:

| Page | Before | Now | Chromium | What it was |
|---|---|---|---|---|
| Script at the end, its sheet names a font and a picture | 612 | 439 | 442 | Styles were first computed after the last script. Now after 16 ms of waiting, when Chromium draws (`Page.ask_meanwhile`) |
| HTML that goes on while a script blocks | 847 | 628 | 649 | The look ahead saw only what was there at first. Now it goes on with each piece (`Parser.look_ahead`) |
| 103 Early Hints | 774 | 643 | 654 | Nobody read them (`take_hints`). As in Chromium only over HTTP/2, and only for files that a cache may keep |
| TLS 1.2 | 490 | 368 | 463 | No session tickets and no False Start (patches in `native/deps/build.sh`) |
| HTTP/1.1, small page | 332 | 286 | 337 | Connections were made when a file needed one. Now a far server gets all six with the first answer |
| Three hosts with `preconnect` | 845 | 727 | 956 | The link did nothing (`Session.preconnect`). Chromium without a window ignores it too |
| 400 files over HTTP/2 | 621 | 546 | 584 | Each request was a packet of its own, and a server gets ten of those before it must answer (`cork`). Beyond 100 requests up to 6 connections are made at once |

- **Order.** Requests that wait go by Chromium's urgency (`Ask.rank`), not by the order of curl's table. HTTP/2 servers read
  it in the `priority` header. Chromium's `i` there is left out.
- **On this machine nothing of it applies**: sending apart, further connections and early ones start only when a connection
  or an answer took 5 ms. A near HTTP/2 server gets each request at once: 70 pictures took 35 instead of 30 ms when all were
  sent at the end of a step, because the server began later.
- **Without gain:** `TCP_QUICKACK` after each read (bundle at 20 ms: 270, 281, 290 ms with and 278, 273, 294 without).
- **One further connection at a time** for more than 100 files lost to several (again with etags at 80 ms: 435 against 272 ms).

## Playwright's own start

In a run of two tests, about half the time is Node: Playwright loads itself, reads the configuration, then forks a worker that
loads it all again, 0.3 to 0.4 s, and a set-up project ends its worker so that the next ones start from nothing. How can that
shrink without a change to what tests see? `nosferatab quick -- COMMAND` (`app/quick.blood`) loads a script into Playwright
that forks workers before Playwright asks. They load Playwright's libraries, none of the project's files, and wait.

- **Never more workers than Playwright may run,** as its own reporter interface tells, so peak memory stays that of the suite.
- **Thrown away if in doubt:** another folder, or a changed variable that Node or Playwright reads while loading, such as `TZ`.
- **Nothing on disk.** Node's own `NODE_COMPILE_CACHE=FOLDER` works beside it and took two tests from 1.9 to 1.8 s.

Linux, 4 cores, 0.1.4, share of the plain run's time: two tests 74%, the 27 tests of `harness/perf/loop` with 4 workers 88%,
the same on one core 100%, 14 of Grafana's tests 100%. It relies on two files inside Playwright (tried with 1.63, 1.64 and
1.66); without them, Playwright starts as always. It speeds up Chromium's runs too.

More workers than cores don't help: the 27 tests take 5.1 s with 4 workers and 5.7 with 8, since each worker's start costs more
processor time than its tests' waits give back.

## Caches

**A cache is the last resort,** since it often hides a slow design: first remove the work, then lay out the data better,
then SIMD. Each needs a size limit, a staleness rule and a measurement. We built the program without each and counted
instructions on ordinary pages (an article, a shop, a dashboard, 1,000 table rows) and on a page made to need it. Last
column: largest figure for ordinary pages, then for the page made for it.

| Cache | Limit | Stale when | Without it |
|---|---|---|---|
| Shaped words (`text/words.blood`) | 2,048 words | Never: the key has the fonts and the text | 1.4% more |
| Shared styles (`style/resolve.blood`) | Emptied with the style tables, when they have grown | The viewport, the root's font size or a sheet changes | 2.5% more; 73% for 2,000 cards that use `var()` |
| The last style of elements alike but for their `style` attribute (`style/resolve.blood`, `like`) | 64 rows | Emptied with the style tables. A stale row does no harm: `with_new_values` compares the whole key | Not measured for the four. About 5% for a jump in react-window with 100,000 rows, whose cells differ in `left` and `top` |
| Values after `var()` (`style/sheets.blood`) | 128 | Never: the key is the text | Nothing; 6% for the same cards |
| Selector answers (`css/matcher.blood`) | 256, and up to 65,536 when they push each other out | Lives for one pass over an unchanged document | Nothing; 9 times as much for `main:has(.last) .t` with 2,000 cards, since each card would search all of `main`. Plain `:has()` and `:nth-child()` gain nothing |
| Positions among siblings (`css/matcher.blood`) | 262,144, only for walks past more than 16 siblings | As above | Not measured for the four. 60 `:nth-child(of)` rules over 2,000 siblings: from 0.5 s to over 12 s |
| Container queries (`style/containers.blood`) | 262,144 answers | An update's walk ends | Not measured for the four. 500 rules over 200 siblings, repeated: from 0.4 s to over 8 s |
| Parsed selectors of `querySelector`, `matches` and `closest` (`css/finder.blood`) | 64 | Never: the key is the text | 83% more for 45,000 calls with three selectors |
| Names that scripts looked up (`dom/index.blood`) | 128 | Each change of the document updates it | 12% more for a page full of queries |
| Live lists such as `children` (`script/lists.blood`) | One list for each collection | The document's version changes | 9% more for the same page |
| Styles of elements that are not displayed, for `getComputedStyle` (`style/explain.blood`) | 1,024 | Any update of styles | With only the last one kept, a read in a hidden tree takes 2.7 us instead of 0.84 |
| Values of computed styles by style and property (`StyleWords` in `native/v8`) | 512 for each page, of up to 64 characters | Styles are computed | Playwright's outline: 10% more time for a document of 400 sections, 20% for a table of 200 rows |
| Elements without `::before` and `::after` (`Styles.bare`) | One bit for each node, made after 32 questions | Styles are computed | 5% more time for the outline of the same document |
| The text of the node read last (`Loan::said` in `native/v8`) | 1, of up to 4,096 characters, only while scripts read texts twice | Any call that can change something | Twice as long for three reads of `nodeValue` in a row |
| Sizes of a box's content (`layout/work.blood`) | 4 for each box | Its content or style changes | 1% more; 6 times as much for flex boxes nested 14 deep |
| Shaped paragraphs that were measured, not placed (`layout/inline/collect.blood`) | 1 for each box, over 64 bytes of text | Its content or style changes | Nothing; 21% for much text in flex boxes |
| Font sizes and heights (`text/fonts.blood`) | 4,096 | Web fonts change | 6% more; 10% for labels on a canvas |
| Installed fonts by name (`native/skia/nt_sk.cc`) | 4,096 | Never: fonts installed later need a restart | 7.6 times as much for 1,500 font styles, and milliseconds for each name on a Mac |
| HarfBuzz fonts by size (`native/text/nt_text.cc`) | 256 for each thread | Never: the key is font and size | 0.5% more; 0.8% for 1,500 sizes |
| Ink of glyphs that `measureText` asked for (`native/skia/nt_sk_canvas.cc`) | 256 glyphs of 1 font and size for each thread, 6 KB | Never: the key is font, size and glyph | 12% more for `measureText` |
| The shape that `isPointInPath` or `isPointInStroke` asked for (`native/skia/nt_sk_canvas.cc`) | 1 for each thread, up to 64 KB of path | Never: the key is the path and the line | 2 times as much for a point in a path of 5 parts, 16 times for one on its stroke |
| Which part of a canvas isn't clear (`native/skia/nt_sk_canvas.cc`) | 16 bytes for each canvas that was drawn on another | Any drawing on it | Each canvas is searched again for each time it is drawn |
| Drawn glyphs (Skia) | Skia's own, 2 MB | Never: the key is font, size and position | 2 to 6% more |
| Decoded images (`native/skia/nt_sk_image.cc`) | 32 MB, least used first | The image is dropped | Nothing for one picture; 19% for five of a page with small images |
| Compiled scripts (V8) | V8's own | V8 decides by age | Nothing on ordinary pages or for loading a page again; 5 times as much for `new Function` with the same text |
| The script that Playwright runs in each document (`native/v8/nt_v8_inspector.cc`) | 1, with its text of 330 KB | Never: the key is the text | Nothing on the four; 1.1 ms more for the first look into each document |
| HTTP answers (`net/cache.blood`) | 50 MB for each context, 6.25 MB for one answer, as in Chromium | As RFC 9111 says | No instructions, but a request for every script, sheet and image of each page. With 4 MB for one answer, 114 files of Base UI under Vitest took Node 50% more CPU time: Vite sent React DOM again for each |
| Files that can't change (`net/lasting.blood`) | 32 MB and 1,024 files for each lane; a file that a page has open is in memory once | Never: only files whose server promises a day or more and that are `immutable`, or scripts, sheets and fonts with a digest in the name. Emptied with the browser's cache and by `Clear-Site-Data` | A quarter of Superset's suite takes 80 s instead of 73, and its server 40 s of CPU instead of 25: 74% of all requests were for files that the test before had just loaded |

Kept state that isn't a cache:

- **What `inherit` takes from the rare group leaves out `transform`, `left`, `width` and the like** (`STILL` in `style/resolve.blood`), so
  the cells of a row that slides, or that has its own place in a virtual list, keep their styles. The row for the last parent is kept.
- The places of all longhands in the one long `style` a script fills (`InlineStyles.listed`): 2.6 KB, dropped when
  another list or another kind of change comes. Copying computed styles onto 1,200 elements takes 0.4 s with it, 2 without.
- **The last frame's layout.** Unchanged boxes keep results and fragment rows; a full layout must give the same. Dropped
  when it grows to three times its first size plus 8,192 rows, or when most of the page is new (`is_mostly_new`).
- **The last result of each subgrid** (`layout/grid/subgrid.blood`): one row each, dropped with the last frame's layout. An
  equal new result gives way to it, so nobody goes through its items again.
- **Where the shapes of a drawing are** (`paint/svg_spots.blood` for clicks, `Page.svg_boxes` for `getBBox` and its like):
  about 100 bytes for each shape, from the first question on, for drawings of at most 200,000 elements. New styles name the
  elements that changed, and only those are looked at again; any layout drops it all, and so does every change where shapes
  depend on named ones (`use`, `textPath`, `clip-path: url()`), and while anything is animated. Moving one of 1,000 groups
  and asking what is under the mouse takes 0.05 ms with it, 2 without.
- **The map for clicks** (`HitMap`) stays when boxes are only transformed in another way, and gets their new matrices: 0.15
  instead of 1.3 ms for each step that drags one of 1,000 boxes.
- **What a trace saw** (`engine/dom/seen.blood`): one bit of each node, none while nobody traces. Each change takes it from the
  node and all around it, as does another tracer from the whole document. Fields, frames, images, open popovers and what is
  scrolled never have it. It halves the time of a traced test on a long page.
- **Reused lists** in layout: 16 paragraphs, 8 line breakers, the lists of a grid's setup.
- **`cssText` of a rule nobody opened** stands in the row of the rule where a copy of its source stood before. The first look
  at its parts, or its way out of the sheet, puts the source back. While a Playwright trace is on, 40% of Grafana's reads
  repeat one.
- **A canvas's font**: setting the same font does nothing.
- **JavaScript strings for atoms** (`Names` in `native/v8/nt_v8_internal.h`): one per atom a script read; names passed to
  `getAttribute` stop at 1,024.
- **Objects of the window that never change** (`World.same`), such as `performance` and `location`: one each per window.
- **Colors divided by alpha** (`native/deps/skia/unpremul.patch`): 64 KB with what Skia's pipeline makes of each color and
  alpha, made once. `getImageData` and PNG files take it instead of the pipeline.

Removed: tables of tag names and recent names hid a slow lookup; the compile-time table `base/known.blood` is quicker.

## Measuring

- **Time:** `blood bench` for a package, `harness` for the browser. Compare ratios with Chromium on one machine. CI runners
  are too noisy for absolute times, so CI gates on instruction and allocation counts (`blood profile --compare`).
- **Memory:** physical footprint (`task_info`) summed over all processes, for Chromium too. Resident size counts shared
  pages twice. Footprint omits clean shared code, so Mac figures are lower than Linux ones for both browsers.
- **In the product:** stage times are always on; `perf` reports them. Script costs are always recorded
  (`engine/script/trace.blood`); after 100 forced layouts only one in 16 is traced, which keeps it free.
- **Layout shifts** (`engine/page/watch.blood`) are tracked only during a profile or timeline, and match Chromium on 45 of
  47 small pages. **A timeline** (`engine/page/record.blood`) runs only between `Browser.start_record` and
  `Browser.take_record`, and lacks garbage collection, raster and network times.

## Rules

1. Measure before optimizing, on arm64, in a release build.
2. Every optimization keeps the slow version in tests as its reference.
3. A cache needs a named key, a named event that empties it, a size limit, and a line in the table above with what it saves.
4. Memory only a command needs is freed when it ends. An idle page holds its document, its results and its script heap,
   nothing else.
