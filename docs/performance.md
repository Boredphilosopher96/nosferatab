# Performance

Goals, measured figures, where the speed comes from, every cache with what it saves, and how to measure.

An agent's loop is change, load or update, look, decide: one start, a few loads, many small updates with a look after each.
So what matters is the *second* frame and the *cost of one more page*, not throughput.

**Goal:** in everything an agent does, twice as fast as the faster of Lightpanda and Chromium, in no more memory than now,
with the same picture. Matching the faster one is the minimum. Speed means latency: every moment an agent waits, video
included. A benchmark that misses is a bug or is explained here. The older goal of ten times Chromium stands where it is
stricter.

## Figures in the README

Whole workflows against the pinned Chromium 161, measured on 27 and 28 December 2026. `docs/assets/make.mjs` draws the
chart from these figures; change both together.

| | Machine | Chromium | Nosferatab | Share |
|---|---|---:|---:|---:|
| A Playwright suite as CI runs it, 4 workers, all tests pass | M1 Max | 6.37 s | 3.18 s | 50% |
| The same with two tests that fail and are tried again | M1 Max | 8.12 s | 4.73 s | 58% |
| Export a chart of 2,000 elements as a picture | M1 Max | 1.27 s | 0.83 s | 65% |
| 34 of Grafana's own Playwright tests: time | M1 Max | 42.9 s | 33.8 s | 79% |
| The same: peak memory | M1 Max | 2,033 MB | 906 MB | 45% |
| The same: time | Linux | 151 s | 90 s | 60% |
| The same: peak memory | Linux | 1,850 MB | 987 MB | 53% |
| Superset's own 126 Playwright tests: time | Linux | 423 s | 379 s | 90% |
| The same: peak memory | Linux | 1,411 MB | 976 MB | 69% |
| Peak memory while an app is developed with Vite | M1 Max | 196 to 208 MB | 81 to 82 MB | 42% at most |

- **The gain depends on the suite.** Playwright, the app's server and the app's own JavaScript take the same time in any
  browser, so a suite made mostly of those, like Superset's, gains less.
- **Few rounds.** Grafana on the Mac is two rounds of ours and one of Chromium, because a language test failed once in
  Chromium's other round. Single runs differ by up to 10%.
- **Memory** is physical footprint on macOS ([Measuring](#measuring)): compare within a row, not across machines.

The first two rows come from `harness/perf/loop`; its [README](../harness/perf/loop/README.md) has the commands.

## Where the speed comes from

**Round trips and setup, not the engine.** A server that answers every command at once shows the floor no browser can go
below. A seven-step session (connect, open, navigate, evaluate, click, read a style, close) takes 7.1 ms with Lightpanda and
still 2.2 ms with no browser; the shop page (11 commands, 5 requests) 4.0 and 1.7 ms. Half of Lightpanda leaves us 1.4 ms
of the session and 0.3 ms of the shop page. Hence:

1. **Have the page ready before it is asked for.** Opening is 3.2 of Lightpanda's 7.1 ms; a pool of blank pages refilled
   while idle makes it a lookup.
2. **Remove round trips.** Each costs 0.1 ms before anyone works. One native command that opens, waits, acts and answers
   replaces 11. Playwright's CDP can't be shortened, so there we approach the floor and publish it beside our figure.
3. **Never make a page wait for housekeeping.** Garbage collection and pool refills happen while idle.

**Steps Chromium takes that we skip.** Blink lays out a changed element in 0.014 ms, and we won't do it in 0.0014. Yet an
agent that changes a class and asks for a picture waits 17 to 33 ms for Chromium, which worked a hundredth of that. The
rest is waiting for the next 60 Hz frame, passing it between processes, copying it back and compressing it. Of 176 MB for
one page, the page's process holds 49.

| Chromium does | We do |
|---|---|
| Waits for a frame tick | Draws when asked |
| Hands pixels from process to process | Rasters and encodes in the process that has the page |
| Compresses the whole picture each time | Keeps compressed bands and redoes the changed ones |
| Holds a full frame, tiles and their copies | Holds one band per raster thread, and frees it after the picture |
| Starts five processes before the first page | Starts one, and V8 only when a page has script |

**Memory comes from sharing V8.** Fifty small scripted pages cost V8 110 MB with an isolate each, 83 MB with compressed
pointers, and 26 MB when eight pages share an isolate and garbage is collected after loading.

### Where it can't

**V8 is the same code in both browsers,** so time in a page's own JavaScript, and the heap its objects need, are equal.
Lightpanda, also on V8, has the same limit: a plain loop takes 38 ms in all three. With many pages open, the Mac figures
give about `(38 + H) / (2.5 + H)` for a page with `H` MB of JavaScript heap beyond the small test page's:

| Extra JavaScript heap per page | Memory against Chromium |
|---|---|
| None | 15x smaller |
| 2 MB | 9x |
| 10 MB, a mid-sized app | 4x |
| 40 MB | 1.8x |

**One scripted page has a floor.** With compressed pointers, V8 and one small scripted page take 5.3 MB, the first system
font 1 to 3 MB. Chromium's tenth is 6.7 MB and half of Lightpanda is 5.8 MB; we expect 8 to 9 MB, about 8x and 1.4x
smaller. A page without script never starts V8 and can meet both.

**DOM work is already fast in Chromium:** selecting, walking and building cost 2 to 7 times less there than in Lightpanda.
Matching Chromium is the goal, and already more than twice Lightpanda.

So the tenth is a gate for time from command to picture and for memory with several pages open. For script-heavy pages it
covers everything outside V8's heap, and we publish the total beside it.

## Baseline

M1 Max, 2026-12-25, `harness/perf`. All runs and how quiet the machine was: [the results](../harness/perf/results/2026-12-25-m1-max.md).
Memory is physical footprint summed over all processes.

| What | Chromium | Lightpanda | Our goal |
|---|---|---|---|
| Launch to a screenshot on disk, blank page | 230 ms | cannot | 23 ms |
| The same, page with web font, shadow, rounded corners | 259 ms | cannot | 26 ms |
| Launch, load a scripted page, print its DOM, exit | 235 ms | 26.7 ms | 13 ms |
| Load a scripted page in a new context, 11 commands | 74 ms | 3.2 to 4.0 ms | 2.0 ms. The floor is 1.7 ms |
| The same as one native command | cannot | cannot | 1 ms |
| Seven-step session over CDP | 65 ms | 7.1 ms | 3.6 ms. The floor is 2.2 ms |
| Change to the video frame that shows it | 16.6 ms | cannot | 2.5 ms |
| Crawl 939 pages, 10 at a time, per page | 3.4 ms | 0.45 ms | 0.23 ms |
| Change a class and take a screenshot, 1,000 elements | 50 ms | cannot | 5 ms |
| Change a class and read a box, over CDP | 0.30 ms | 0.11 ms | as near the floor of about 0.1 ms as we can |
| Memory, one scripted page | 67 MB | 11.6 MB | 8 MB. Half is 5.8 MB, and V8 alone takes 5.3 |
| Memory, 10 pages | 432 MB | 35 MB | 17.5 MB |
| Memory, 50 pages | 1,974 MB | 136 MB | 68 MB |
| Build, walk, select, parse 20,000 rows in the page | 37 ms | 119 ms | 37 ms |

Lightpanda draws only text (no backgrounds, borders, images or page fonts), so we never compare pictures with it.

## Fixed costs and what is put off

- **V8's interfaces are built on first use.** V8 from process start to the end of a small script with 120 interfaces, on
  the Mac: 4.9 ms and 11.1 MB with all on the global object, 3.3 ms and 8.7 MB from a startup snapshot, 2.4 ms and 5.8 MB
  built when a script first names each. V8's memory switches save at most 0.3 MB and are left alone.
- **The first system font** costs 5.8 ms, more than V8, so it loads on its own thread, only when a page uses one.
- **A new context gets nothing set up,** since every page pays for it. JavaScript-written web APIs are stand-ins in V8's
  template (`Late` in `engine/script/js.blood`); first use runs the script that makes its group. The fetch library finishes
  only classes a page sees. The program carries a 0.5 MB snapshot of a new context, made by `tools/build.sh` so it can't
  differ from the program: copying it takes 7 million instructions against 13 to build one (V8's bare context: 4). A
  snapshot with the setup scripts run would cost 0.12 MB per page, more than it saves. The snapshot holds the document's
  classes, a `div`, a style and a click, each used once, because V8 sorts a class's methods on first use, a third of the
  first click's instructions in every page.
- **Answers don't wait.** After a click, new styles and a frame that only checks what is under the pointer and whether the
  focused element keeps focus wait for the driver's next question, up to 0.5 ms (`Realm.put_off_check`). Further input lets
  them go first.
- **Loads don't wait.** A document is parsed up to its first script before its page has a script world
  (`Page.begin_ahead`), so the server works on style sheets meanwhile. No command finds the page in that state, and a driver
  with a per-document script gets the plain order. Once every web font a style names has arrived, `load` doesn't wait for
  layout, which follows after 0.5 ms or when asked (`Page.lay_out_owed`). That took a quarter off the time to `load` on the
  one-card page.

## What one step costs on a heavy app

A React dashboard with 5,000 rows, a virtual table and canvas charts (`harness/perf/dashboard`); an agent acts, waits two
animation frames as Playwright does, and takes a screenshot. Linux x64, median, ms:

| Step | Before | Now | Chromium | What it was |
|---|---|---|---|---|
| Load until ready | 390 | 250 | 280 | V8 left line numbers out while compiling, and compiled the 2.7 MB bundle again for each `Error` that a framework made |
| Hover a chart | 34 | 10 | 150 | Two ticks of a 60 Hz display that nobody looks at |
| Scroll the table | 33 | 15 | 134 | The same, and a full garbage collection after every pause: 22 to 45% of a step's instructions |

**Pauses between steps.** After 2 s idle, a page above 64 MB used to get V8's most thorough collection, which repeats until
it finds nothing and forgets what V8 learned about the code. With 50,000 rows and 3 s pauses, 14 steps took 28.5 s of CPU,
11.3 of it in pauses; Chromium 12. Now V8 only starts marking on its other threads then, and the thorough collection waits
for 30 s of silence: 14.5 s. The price is memory during short pauses: 1,300 MB at most instead of 300 (Chromium 1,650).

None of these was a slow loop. Look for work nobody needs before making work faster:

- **Frames without a wait** (`Timeline.hurry`). For 8 frames after a command, the page clock jumps to the next frame when
  the page waits for nothing else. The page still sees frames 16.7 ms apart, and its timers, `Date` and `performance.now()`
  move along. Not while a request is open (servers don't hurry) or something moves in a recording; 1 frame while a button is
  held, since pages time drags. Between driver steps, a timer that came early this way waits for the system clock
  (`Realm.take_timers`): an app that takes focus 200 ms after a click must not do it mid-steps that Chromium finishes first.
  No timer waits while the driver only awaits a script's promise, while one of its looks is kept (`turn_ahead`), or once
  page and driver were still for 15 ms.
- **Known files with the page** (`engine/net/ahead.blood`). Each test opens the app in a new context with an empty cache, so
  it waits one round trip after another as scripts load scripts. The browser remembers which scripts, style sheets and fonts
  an address needed last time and requests them with the page. Each context still downloads them, so none is stale, and
  events, HAR and resource timing begin when the page asks. Off when a driver answers requests or disables the cache, with a
  service worker, and with a profile. Files the page stopped using are forgotten; only the server can notice them. Over
  HTTP/1.1 at most four requests run when an early one starts, leaving the page two connections; otherwise Grafana's data
  waited behind 70 files. `--no-early-requests` turns it off.
- **Short timers without a wait** (`HEAD_START` in timers.blood). React holds back a lazily loaded part for up to 300 ms
  after a placeholder shows; Playwright polls after 20, 50, 100, 100, then 500 ms, so it just missed it and waited half a
  second more. From page start to first input, the clock skips timers, 300 ms in all. Not after input (a search field waits
  for the last key), not within 15 ms of a command (a test asking right after a load sees the placeholder), and not with a
  request or connection open, a worker, a frame, or motion in a recording. A 27-test suite went from 14.9 to 12.2 s.
- **Questions that wait here** (`agent/driver/looks.blood`). An assertion not yet true, or an action on a missing element,
  makes Playwright poll after 20, 50, 100, 100, then every 500 ms: what appears after 280 ms is seen after 770. The question
  only reads, so the driver keeps it, re-asks whenever the page settles, and answers once true or after 400 ms. Meanwhile
  nobody acts, so the page clock moves to its next timer, also after input, by at most 1 s per question. Errors go out at
  once, other commands proceed, same limits as above. It recognizes Playwright's functions by their text; unknown ones are
  answered as before. The same 27 tests: 7.2 s without videos (Chromium 16.1); with videos and traces 10.5 instead of 15.0 s
  (Chromium 18.5); with 4 workers, two failing tests and retries 6.9 instead of 8.4 (Chromium 10.5). What remains is mostly
  server answers and Playwright's video encoder.
- **The compiler sees the whole program.** Blood inlines nothing across source files without `--lto thin`; with it a page
  takes 14 to 23% fewer instructions. `--pgo` adds nothing.

## What a read from JavaScript costs

A call into the engine costs about 90 ns, mostly the crossing. So C++ answers what it can from the columns the engine lends
([architecture](architecture.md)). Linux x64, ns per read, 10,000 elements:

| Read | Before | Now | Chromium |
|---|---|---|---|
| `className` | 91 | 15 | 17 |
| `id` | 91 | 26 | 34 |
| `tagName`, `nodeName` | 103 | 11 | 24 |
| `localName` | 91 | 10 | 12 |
| `getAttribute('data-i')`, another value on each element | 152 | 27 | 47 |
| `hasAttribute` | 130 | 15 | 27 |
| `title`, read over and over | 91 | 27 | 19 |
| `title`, the first time | 110 | 40 | 900 |
| `list[i]` with `list.length` | 200 | 18 to 23 | 20 to 23 |
| `for (const e of list)`, per element | 310 | 83 | 77 |
| `[...list]`, per element | 328 | 3 | 3 |

Chromium keeps a JavaScript string per attribute value: slow first read, quick after. We make a new string each time,
except for `class`.

## Caches

**A cache is the last resort,** since it often hides a slow design: first remove the work, then lay out the data better,
then SIMD. Each needs a size limit, a staleness rule and a measurement. We built the program without each and counted
instructions on ordinary pages (an article, a shop, a dashboard, 1,000 table rows) and on a page made to need it. Last
column: largest figure for ordinary pages, then for the page made for it.

| Cache | Limit | Stale when | Without it |
|---|---|---|---|
| Shaped words (`text/words.blood`) | 2,048 words | Never: the key has the fonts and the text | 1.4% more; 8% for labels on a canvas |
| Shared styles (`style/resolve.blood`) | Emptied with the style tables, when they have grown | The viewport, the root's font size or a sheet changes | 2.5% more; 73% for 2,000 cards that use `var()` |
| Values after `var()` (`style/sheets.blood`) | 128 | Never: the key is the text | Nothing; 6% for the same cards |
| Selector answers (`css/matcher.blood`) | 256, and up to 65,536 when they push each other out | Lives for one pass over an unchanged document | Nothing; 9 times as much for `main:has(.last) .t` with 2,000 cards, since each card would search all of `main`. Plain `:has()` and `:nth-child()` gain nothing |
| Positions among siblings (`css/matcher.blood`) | 262,144, only for walks past more than 16 siblings | As above | Not measured for the four. 60 `:nth-child(of)` rules over 2,000 siblings: from 0.5 s to over 12 s |
| Container queries (`style/containers.blood`) | 262,144 answers | An update's walk ends | Not measured for the four. 500 rules over 200 siblings, repeated: from 0.4 s to over 8 s |
| Parsed selectors of `querySelector`, `matches` and `closest` (`css/finder.blood`) | 64 | Never: the key is the text | 83% more for 45,000 calls with three selectors |
| Names that scripts looked up (`dom/index.blood`) | 128 | Each change of the document updates it | 12% more for a page full of queries |
| Live lists such as `children` (`script/lists.blood`) | One list for each collection | The document's version changes | 9% more for the same page |
| Rules of the element that `getComputedStyle` read last (`style/explain.blood`) | 1 | Any update of styles | 70% more for 10 values of each of 300 hidden elements |
| Sizes of a box's content (`layout/work.blood`) | 4 for each box | Its content or style changes | 1% more; 6 times as much for flex boxes nested 14 deep |
| Shaped paragraphs that were measured, not placed (`layout/inline/collect.blood`) | 1 for each box, over 64 bytes of text | Its content or style changes | Nothing; 21% for much text in flex boxes |
| Font sizes and heights (`text/fonts.blood`) | 4,096 | Web fonts change | 6% more; 10% for labels on a canvas |
| Installed fonts by name (`native/skia/nt_sk.cc`) | 4,096 | Never: fonts installed later need a restart | 7.6 times as much for 1,500 font styles, and milliseconds for each name on a Mac |
| HarfBuzz fonts by size (`native/text/nt_text.cc`) | 256 for each thread | Never: the key is font and size | 0.5% more; 0.8% for 1,500 sizes |
| Drawn glyphs (Skia) | Skia's own, 2 MB | Never: the key is font, size and position | 2 to 6% more |
| Decoded images (`native/skia/nt_sk_image.cc`) | 32 MB, least used first | The image is dropped | Nothing for one picture; 19% for five of a page with small images |
| Compiled scripts (V8) | V8's own | V8 decides by age | Nothing on ordinary pages or for loading a page again; 5 times as much for `new Function` with the same text |
| HTTP answers (`net/cache.blood`) | 32 MB for each context, 4 MB for one answer | As RFC 9111 says | No instructions, but a request for every script, sheet and image of each page |

Kept state that isn't a cache:

- **The last frame's layout.** Unchanged boxes keep their results and their fragment-tree rows; that is the design, and a
  full layout must give the same. Without the results, 36 layouts after small changes took over 3 times as much; without
  the rows, 120 took 55% more. All is dropped when it grows to three times its first size plus 8,192 rows, or when over
  4,096 nodes joined and they are three quarters of the page (`is_mostly_new`): continuing built every box twice, and 6,000
  new paragraphs went from 58 to 34 ms, 6,000 table rows from 93 to 65.
- **Reused lists,** so layout doesn't allocate: 16 paragraphs and 8 line breakers. They save 0.3 to 0.9%.
- **A canvas's font.** Setting the font it already has does nothing; without that, 45% more for a script that sets the same
  font before each measurement.
- **JavaScript strings for atoms** (`Names` in `native/v8/nt_v8_internal.h`): an atom never changes text, so nothing goes
  stale. At most one per atom, only for tags and `class` values a script read. The table of names scripts pass to
  `getAttribute` stops at 1,024.

Removed: a table of tag names and one of recently met names hid a slow lookup; 10,000 table rows as `innerHTML` took 46 ms
instead of 27 without one. A compile-time table (`base/known.blood`) replaced both and is quicker. A second table of
installed fonts in front of the one above saved 0 to 0.7%.

## How each stage stays cheap

| Cost | Approach |
|---|---|
| Starting V8 | Only when a page has script or an agent evaluates some, on its own thread, each interface built when first used |
| Starting system fonts | Only when a page uses one, on its own thread while the page loads |
| Opening a page | An idle lane keeps the next blank page ready |
| Reading the DOM from script | V8 fast calls that read the node table directly, for the getters a profile shows |
| Matching selectors | Rules bucketed by rightmost id, class or tag; ancestor filter as in Blink; style sharing between like siblings |
| Recomputing after a change | Invalidation sets built from the selectors, so `.open` touches only what it can affect |
| Layout | Results cached by constraint space and kept between layouts. Only changed boxes and their neighbors are laid out again, with the same result as a full layout (`engine/layout/kept.blood`); only what changed is copied into the fragment tree while every fragment keeps its row (`patch.blood`) |
| `@scope` | Scope roots for the element and its ancestors, by sheet and rule, inherited from the parent; they last one matcher, so one unchanged document |
| Shaping | A cache by word, font and size, as in Blink |
| Painting | Display list pieces kept per stacking context; only tiles whose content changed are drawn |
| Encoding | PNG bands compressed separately and in parallel; unchanged bands aren't recompressed |
| Allocation | Columns that grow and are reused; no per-node allocation in style, layout or paint |

## Budgets

Targets set before the first measurement. Measured results are [above](#what-one-step-costs-on-a-heavy-app) and in the
[README](../README.md#performance). A target that proves wrong is changed here, with the measurement that showed it.

| Step | Load 1,000 elements | Change a class |
|---|---|---|
| Command in, answer out | 0.1 ms | 0.1 ms |
| Parse | 0.3 ms | |
| Style | 0.5 ms | 0.02 ms |
| Layout | 0.7 ms | 0.03 ms |
| Paint | 0.2 ms | 0.05 ms |
| Raster, 1280x720, four threads | 0.8 ms | 0.3 ms |
| PNG, four threads | 0.7 ms | 0.3 ms |
| **Sum** | **3.3 ms** | **0.8 ms** |

| What | Target |
|---|---|
| Command start to PNG on disk, page without script | 11 ms. The gate is 23 ms |
| The same with script | 15 ms at first, then 11 ms. V8's own 5 ms must overlap fetch and parse |
| New context, with a blank page ready | 2.5 ms |
| `evaluate 1`, measured at the socket | 0.06 ms |
| Simple DOM getter from JavaScript | 10 ns |
| Script time of a page | No slower than Chromium |

**Memory.** [Architecture](architecture.md) budgets a process at 16 MB with 10 contexts and 56 MB with 50. V8's share,
measured on the Mac with empty DOM stand-ins:

| V8's footprint | 1 context | 10 contexts | 50 contexts |
|---|---|---|---|
| Four to an isolate, garbage collected after each load | 5.2 MB | 10.1 MB | 32 MB |
| The same without that collection | | 13.2 MB | |
| An isolate each | 5.3 MB | 19.8 MB | 83 MB |

| Ours | One context | Each more |
|---|---|---|
| Document, styles, fragments, display list of 1,000 elements | 0.22 MB | 0.22 MB |
| Fonts, glyphs, network, thread stacks | 1.5 MB | 0.25 MB at most |

Band buffers are freed when the picture is done, so they aren't listed. **An element's 220 bytes:** node 32, text 24, style
reference 4, layout result and cache 100, display list 40, the rest 20. Each package tests its share.

## Measuring

- **Time:** `blood bench` for a package, `harness` for the browser. Compare ratios with Chromium on one machine. CI runners
  are too noisy for absolute times, so CI gates on instruction and allocation counts (`blood profile --compare`), which
  repeat.
- **Memory:** physical footprint (`task_info`) summed over all processes, for Chromium too. Resident size counts shared
  pages twice. Footprint omits clean shared code, so Mac figures are lower than Linux ones, for both browsers.
- **In the product:** stage times are always on (a clock read per stage costs nothing); `perf` reports them to agents.
- **Script costs** are always recorded (`engine/script/trace.blood`): the line that forced a layout, the line that changed
  the page before it, and tasks of 50 ms or more. A stack walk takes 1 to 2 us, so after the first 100 forced layouts only
  a random one in 16 is traced. Setting a width and reading it back 20,000 times took 146 ms without the record, 196 ms
  with every layout traced, and no more than without it when sampled (Linux x64, three runs each).
- **What a viewer sees** (`engine/page/watch.blood`) is tracked only during a profile or timeline, since the page must be
  laid out whenever Chromium would show it. Layout shifts score as in Chromium: on 45 of 47 small pages the sum matches to
  six digits. Shadows and outlines are slightly off. Without scroll anchoring, a page growing above a scrolled view shifts
  here and not in Chromium.
- **A timeline** (`engine/page/record.blood`) has every task, parse, script, call, timer, frame, event, style, layout and
  paint with start and end, and the calling lines of each forced layout. It runs only between `Browser.start_record` and
  `Browser.take_record`, across navigations. It lacks garbage collection, raster and network times.

## Rules

1. Measure before optimizing, on arm64, in a release build.
2. Every optimization keeps the slow version in tests as its reference.
3. A cache needs a named key, a named event that empties it, a size limit, and a line in the table above with what it saves.
4. Memory only a command needs is freed when it ends. An idle page holds its document, its results and its script heap,
   nothing else.
