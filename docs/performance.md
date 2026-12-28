# Performance

## The problem

**Fast at what?** An agent's loop is: change, load or update, look, decide. Its engine time is one
start, a few loads, and many small updates with a look after each. So the numbers that matter are the
*second* frame and the *cost of one more page*, not a throughput score.

## The goal

**In everything an agent does, twice as fast as the faster of Lightpanda and Chromium, in no more memory than
now, and with the same picture.** At least as fast as the faster one is the minimum. Speed means latency:
every moment an agent waits, not only screenshots. Video is part of it. A benchmark that misses is a bug or
is explained in this file. The older goal of ten times Chromium stands where it is stricter.

### Where can twice Lightpanda come from?

**What if the browser took no time at all?** We measured that, with a server that answers every command at
once. A session of seven steps (connect, open, navigate, evaluate, click, read a style, close) takes 7.1 ms with
Lightpanda and still 2.2 ms with no browser. The shop page, 11 commands and 5 requests, takes 4.0 ms and 1.7 ms.
So half of Lightpanda's total leaves us 1.4 ms of the session and 0.3 ms of the shop page.

That gives three rules:

1. **Have the page ready before it is asked for.** Opening is 3.2 of Lightpanda's 7.1 ms. A pool of finished blank
   pages, refilled while idle, makes it a lookup.
2. **Remove round trips.** Each costs an agent 0.1 ms before anyone works. One native command that opens, waits,
   acts and answers replaces 11, and there the browser's own time is all that counts. Playwright's CDP can't be
   shortened, so over CDP we approach the floor and publish it beside our figure.
3. **Never make a page wait for housekeeping.** Collecting garbage and refilling pools happen while idle.

**Memory comes from sharing V8.** Fifty small scripted pages cost V8 110 MB with an isolate each, 83 MB with
compressed pointers, and 26 MB when eight pages also share an isolate and garbage is collected after loading.

### Where can a factor of ten come from?

Not from better algorithms. Blink lays out a changed element in 0.014 ms, and we won't do that in
0.0014. Yet an agent that changes a class and asks for a picture waits 17 to 33 ms for Chromium. The
engine worked for a hundredth of that. The rest is machinery: waiting for the next 60 Hz frame,
passing the frame between processes, copying it back, and compressing it. Memory tells the same story.
Of 176 MB for one page, the process that holds the page has 49.

So the factor comes from **what we never do**, and the plan is to remove whole steps:

| Chromium does | We do |
|---|---|
| Waits for a frame tick | Draws when asked |
| Hands pixels from process to process | Rasters and encodes in the process that has the page |
| Compresses the whole picture each time | Keeps compressed bands and redoes the changed ones |
| Holds a full frame, tiles and their copies | Holds one band per raster thread, and frees it after the picture |
| Starts five processes before the first page | Starts one, and V8 only when a page has script |

### Where it can't

**V8 is the same code in both browsers.** Time inside a page's own JavaScript is equal, and so is the
heap its objects need. Lightpanda, also built on V8, has the same limit: a plain loop takes 38 ms in all
of them. With many pages open, the Mac figures below give about `(38 + H) / (2.5 + H)` for a page with
`H` MB of JavaScript heap beyond the small test page's:

| Extra JavaScript heap per page | Memory against Chromium |
|---|---|
| None | 15x smaller |
| 2 MB | 9x |
| 10 MB, a mid-sized app | 4x |
| 40 MB | 1.8x |

**One page with script has a floor.** With compressed pointers, a process with V8 and one small page of script
takes 5.3 MB, and the first system font 1 to 3 MB. Chromium's tenth is 6.7 MB and half of Lightpanda is 5.8 MB. We
expect 8 to 9 MB, about 8x and 1.4x smaller. A page without script never starts V8 and can meet both.

**Work inside the DOM is already fast in Chromium.** Selecting, walking and building there cost 2 to 7
times less than in Lightpanda. Matching Chromium is the goal, and it is already more than twice Lightpanda's speed.

So the tenth is a gate for time from command to picture, and for memory with several pages open. For
script-heavy pages it covers everything outside V8's heap, and we publish the total beside it.

## Baseline

Measured on 2026-12-25 on an M1 Max with `harness/perf`. Everything measured, and how quiet the machine
was, is in [the results](../harness/perf/results/2026-12-25-m1-max.md). Memory is physical footprint,
summed over all processes.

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

**Lightpanda does draw something now.** Since version 1 it has a layout engine and writes PNG files, but
only text: no backgrounds, borders, images or page fonts. So it can't answer our question, and we don't
compare pictures with it.

**Fixed costs on the Mac.** V8 from process start to the end of a small script, with 120 interfaces: 4.9 ms
and 11.1 MB with all of them on the global object, 3.3 ms and 8.7 MB from a startup snapshot, and 2.4 ms and
5.8 MB when each interface is built the first time a script names it. **So we build them on first use.** V8's memory switches save at most 0.3 MB and are left alone. The first system font
costs 5.8 ms, more than V8, so it is asked for on its own thread, and only when a page uses one.

**What a new page costs.** Every page needs a V8 context, and whatever is put into one is paid for by every
page. So nothing is set up there: web APIs written in JavaScript have stand-ins in V8's template (`Late` in
`engine/script/js.blood`), and the first use of one runs the script that makes its group. The fetch library
finishes only the classes that a page gets to see. The shipped program also carries a snapshot of a new
context, 0.5 MB, which `tools/build.sh` makes, so it can't differ from the program. Copying it takes 7 million
instructions instead of 13 to build one, and V8's own bare context is 4 of these. A snapshot of a context with
the setup scripts run costs more than the scripts it saves: 0.12 MB in each page.
The snapshot holds the classes of the document, a `div`, a style and a click, used once each: V8 sorts the
methods of a class at its first use, and that took a third of the first click's instructions in every page.

**What an answer doesn't wait for.** After a click a driver asks what came of it. New styles, and a frame that
only looks for what is under the pointer and whether the focused element can keep focus, wait for that question,
up to 0.5 ms (`Realm.put_off_check`). Further input lets them go first, as before.

**What a load doesn't wait for.** A document's bytes are parsed to the first script before its page has a world for
scripts (`Page.begin_ahead`), so that the server works on the style sheets meanwhile. No command finds the page
like that, and a driver with a script of its own for each new document gets the plain order. Once every web font
that a style names is here, the `load` event doesn't wait for the layout, which follows after 0.5 ms or when
something asks for it (`Page.lay_out_owed`). On the page with one card this took a quarter off the time to the `load` event.

## Budgets

These are targets from before the first measurement. What is measured since stands [below](#what-one-step-costs-on-a-heavy-app)
and in the [README](../README.md#performance). A target that proves wrong is changed here, with the measurement
that showed it.

### Time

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

### Memory

[Architecture](architecture.md) sets the budget for a whole process: 16 MB with 10 contexts and 56 MB with 50.
V8's share is measured on the Mac, four contexts to an isolate, with empty stand-ins for the DOM:

| V8's footprint | 1 context | 10 contexts | 50 contexts |
|---|---|---|---|
| Four to an isolate, garbage collected after each load | 5.2 MB | 10.1 MB | 32 MB |
| The same without that collection | | 13.2 MB | |
| An isolate each | 5.3 MB | 19.8 MB | 83 MB |

| Ours | One context | Each more |
|---|---|---|
| Document, styles, fragments, display list of 1,000 elements | 0.22 MB | 0.22 MB |
| Fonts, glyphs, network, thread stacks | 1.5 MB | 0.25 MB at most |

A band buffer is not in the table because it is freed when the picture is done.

**The 220 bytes of an element:** node 32, its text 24, style reference 4, layout result and cache 100,
display list 40, everything else 20. Each package tests its own share.

## Measuring

- **Time:** `blood bench` for one package, `harness` for the whole browser. Compare ratios with
  Chromium on one machine. Shared CI runners are too noisy for absolute times, so there we gate on
  instruction and allocation counts (`blood profile --compare`), which repeat.
- **Memory:** physical footprint (`task_info`), summed over all processes, for Chromium too. Resident
  size counts shared pages twice. Footprint leaves out clean shared code, so a Mac figure is lower than
  the Linux ones above, for both browsers.
- **In the product:** stage times are always on, since a clock read per stage costs nothing. `perf`
  reports the same figures to agents.
- **What scripts cost** is always recorded too (`engine/script/trace.blood`): which line forced a layout, which
  line had changed the page before it, and tasks of 50 ms or more. A stack walk takes 1 to 2 us, so after the
  first 100 forced layouts only a random one in 16 is traced. Setting a width and reading it back 20,000 times
  took 146 ms without the record, 196 ms with every layout traced, and no more than without it when sampled
  (Linux x64, three runs each).
- **What a viewer sees** (`engine/page/watch.blood`) is followed only while a profile or a timeline runs, since the page
  has to be laid out whenever Chromium would show it. Layout shifts score as in Chromium: on 45 of 47 small pages
  the sum is the same to six digits. Shadows and outlines are a little off. Without scroll anchoring, a page that grows above a scrolled view
  shifts here and not in Chromium.
- **A timeline** (`engine/page/record.blood`) has every task, parse, script, call, timer, frame, event, style, layout and
  paint with its start and end, and the calling lines of each forced layout. It runs only between
  `Browser.start_record` and `Browser.take_record`, and goes on over navigations. It doesn't know
  garbage collection, raster or network times.

## What one step costs on a heavy app

**Why did a step take 33 ms when the engine worked for 8?** We took a React dashboard with 5,000 rows, a
virtual table and canvas charts (`harness/perf/dashboard`), and an agent that acts, waits for two animation
frames as Playwright does, and takes a screenshot. Linux x64, median, ms:

| Step | Before | Now | Chromium | What it was |
|---|---|---|---|---|
| Load until ready | 390 | 250 | 280 | V8 left line numbers out while compiling, and compiled the 2.7 MB bundle again for each `Error` that a framework made |
| Hover a chart | 34 | 10 | 150 | Two ticks of a 60 Hz display that nobody looks at |
| Scroll the table | 33 | 15 | 134 | The same, and a full garbage collection after every pause: 22 to 45% of a step's instructions |

An agent also thinks between its steps. After 2 s of that a page above 64 MB used to get V8's most thorough
collection, which repeats itself until it finds nothing more, and forgets what V8 has learned about the code. With
50,000 rows and pauses of 3 s, 14 steps took 28.5 s of processor time, 11.3 of it in the pauses. Chromium took 12. Now V8 only
starts to mark on its other threads then, and the thorough one waits for 30 s of silence: 14.5 s. The price is memory
during short pauses, 1,300 MB at most instead of 300 (Chromium 1,650).

None of these was a slow loop. So look for work that nobody needs before you make work faster:

- **Frames without a wait** (`Timeline.hurry`). For 8 frames after a command, the page's clock moves on to the
  next frame when the page waits for nothing else. The page still sees frames 16.7 ms apart, and its timers,
  `Date` and `performance.now()` move along. It doesn't happen while a request is open, since servers don't
  hurry, nor while something moves in a recording. While a button is held it is 1 frame, because pages measure how long a drag
  takes. While the driver goes from one step to the next, a timer that came early this way waits until the
  system's clock is there too (`Realm.take_timers`): an app that takes the focus 200 ms after a click must not do it
  in the middle of steps that Chromium finishes before. While the driver only waits for a script's promise, while a look
  of its is kept (`turn_ahead`), or once page and driver were still for 15 ms, no timer waits.
- **Known files with the page** (`engine/net/ahead.blood`). Each test opens the app in a new context, whose cache is
  empty, so it waits for one round trip after the other: the page names a script, which loads another. The browser
  remembers which scripts, style sheets and fonts an address needed at its last visit, and sends for them together with
  the page. Each context still downloads them, so none is old, and nobody hears of a request before the page asks: events,
  HAR and resource timing begin there. It is off when a driver answers requests or turns the cache off, with a service
  worker, and in a browser with a profile. A file that the page no longer uses is forgotten; the server is all that
  can notice it. With HTTP/1.1 at most four requests are under way when an early one starts, because the page's own need
  the other two connections: without that, Grafana's data waited behind 70 files. `--no-early-requests` turns it off.
- **Short timers without a wait** (`HEAD_START` in timers.blood). React holds back a part of a page that it loads later
  for up to 300 ms after a placeholder shows. Playwright looks after 20, 50, 100, 100 and then 500 ms, so it just missed
  such a page and waited for another half second. From the start of a page to the first input its clock skips timers, 300
  ms in all. Not after input, because between the keys of a word no time may pass for a search field that waits for
  the last one. Not within 15 ms of a command, so that a test which asks right after a load sees the placeholder. And not
  with a request or connection open, a worker, a frame, or something that moves in a recording. A suite of 27 tests went from
  14.9 to 12.2 s.
- **Questions that wait here** (`agent/driver/looks.blood`). An assertion that isn't true yet, or an action on an element
  that isn't there yet, makes Playwright ask again after 20, 50, 100, 100 and every 500 ms, and sleep in between: what is
  there after 280 ms is seen after 770. The question only reads, so the driver keeps it, asks it again whenever the page
  comes to rest after it did something, and answers as soon as it is true, or after 400 ms. While it waits nobody acts on
  the page, so the page's clock moves on to its next timer, also after input, by 1 s at most for one question. Errors go
  out at once, other commands go on, and the same limits as above apply. It knows Playwright's functions by their text;
  one that it doesn't know is answered as ever. The same 27 tests: 7.2 s without videos (Chromium 16.1), and with
  videos and traces 10.5 instead of 15.0 s (Chromium 18.5). With 4 workers, two failing tests and retries, 6.9 s instead
  of 8.4 (Chromium 10.5). What is left of a test there is mostly the server's answers and Playwright's video encoder.
- **The compiler sees the whole program.** Blood inlines nothing from one source file into another without
  `--lto thin`. With it a page takes 14 to 23% fewer instructions. Profiles for the compiler (`--pgo`) add nothing.

## What a read from JavaScript costs

An answer from the engine costs about 90 ns, most of it the way there and back. So C++ gives what it can from the
columns that the engine lends (see [the architecture](architecture.md)). Linux x64, ns for each read, 10,000 elements:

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

Chromium keeps a JavaScript string for each value of an attribute. That makes the first read slow and the next ones
quick. We make a new string each time, unless the value is that of `class`.

## Caches

**A cache is the last resort,** because it often hides a slow design: first remove the work, then lay out the
data better, then use SIMD. A cache needs a size limit, a rule for when an entry is stale, and a measurement. We
built the program once without each of these and counted instructions, on ordinary pages (an article, a shop, a
dashboard, 1,000 table rows) and on pages made to need that cache. The last column gives the largest number for
ordinary pages first, then the one for the page made for it.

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

These are not caches, though they keep things:

- **The layout of the last frame.** Boxes that did not change keep their results, and their rows in the fragment
  tree. That is the design, and a full layout must give the same. Without the results, 36 layouts after small changes
  took over 3 times as much. Without the rows, 120 of them took 55% more.
  Everything is dropped when it has grown to three times its first size plus 8,192 rows.
  It is also dropped when more than 4,096 nodes joined and they are three quarters of the page (`is_mostly_new`). Going
  on from what is left built all boxes twice: 6,000 new paragraphs took 58 ms and now 34, 6,000 table rows 93 and 65.
- **Lists to use again,** so that layout does not allocate: 16 paragraphs and 8 line breakers. They save 0.3 to 0.9%.
- **The font of a canvas.** Setting the text it already has does nothing. Without that, 45% more for a script that sets
  the same font before each measurement.

What did not stay: a table for names of tags and one for names lately met hid a slow lookup. 10,000 table rows as
`innerHTML` took 46 ms instead of 27 without one of them. A table made at compile time (`base/known.blood`) replaced
both, and is quicker. A second table of installed fonts by name, in front of the one above, saved 0 to 0.7%.

JavaScript's strings for atoms (`Names` in `native/v8/nt_v8_internal.h`) are no cache: an atom never gets another
text, so no entry goes out of date. There is at most one for each atom, and only for tags and values of `class`
that a script has read. The table of names that scripts give to `getAttribute` stops at 1,024.

## Figures in the README

Whole workflows against the pinned Chromium 161, measured on 27 and 28 December 2026. `docs/assets/make-charts.mjs`
draws the chart from the same figures, so change both together.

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

What to keep in mind:

- **The gain depends on the suite.** The browser is only part of a test run. Playwright, the app's server and the app's own
  JavaScript take the same time with any browser, so a suite that is mostly those gains less. Superset is one.
- **Few rounds.** Grafana on the Mac is two rounds of ours and one of Chromium, because a language test failed once in
  Chromium's other round. Single runs differ by up to 10%.
- **Memory** is the physical footprint on macOS, as [above](#measuring), so compare within a row, not between machines.

The first two rows come from `harness/perf/loop`, whose [README](../harness/perf/loop/README.md) has the commands.

## Where the time should go, and what we do about it

| Cost | Approach |
|---|---|
| Starting V8 | Only when a page has script or an agent evaluates some, on its own thread, with each interface built when first used |
| Starting system fonts | Only when a page uses one, on its own thread while the page loads |
| Opening a page | An idle lane keeps the next blank page ready |
| Reading the DOM from script | V8 fast calls that read the node table directly, for the getters a profile shows |
| Matching selectors | Rules bucketed by rightmost id, class or tag; ancestor filter as in Blink; style sharing between like siblings |
| Recomputing after a change | Invalidation sets built from the selectors, so that `.open` touches only what it can affect |
| Layout | Results cached by constraint space, and kept from one layout to the next. Only changed boxes and those around them are laid out again, with the same result as a full layout (`engine/layout/kept.blood`). Only what changed is copied into the fragment tree while every fragment keeps its row (`patch.blood`) |
| `@scope` | The roots of each scope for the element asked about and its ancestors, by sheet and rule. An element takes over its parent's. They last for one matcher, so for one unchanged document |
| Shaping | A cache by word, font and size, as in Blink |
| Painting | Display list pieces kept per stacking context. Only tiles whose content changed are drawn |
| Encoding | PNG bands compressed separately and in parallel. A band that did not change is not compressed again |
| Allocation | Columns that grow and are reused. No allocation per node in style, layout or paint |

## Rules

1. Measure before optimizing, on arm64, in a release build.
2. Every optimization keeps the slow version in tests as its reference.
3. A cache needs a named key, a named event that empties it, a size limit, and a line in the table above with what it saves.
4. Memory that only a command needs is freed when the command ends. An idle page holds its document,
   its results and its script heap, nothing else.
