# Performance

## The problem

**Fast at what?** An agent's loop is: change, load or update, look, decide. Its engine time is one
start, a few loads, and many small updates with a look after each. So the numbers that matter are the
*second* frame and the *cost of one more page*, not a throughput score.

## The goal

**Ten times faster than headless Chromium, in a tenth of its memory, and level with Lightpanda on work
that needs no rendering.** A benchmark that misses is a bug or is explained in this file.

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

**One page with script has a floor.** A process with V8 and one small script takes 5.8 MB, and the first
system font 1 to 3 MB. Chromium's tenth is 6.7 MB. We expect 10 to 12 MB there, which is 6x and level
with Lightpanda's 11.6 MB. A page without script never starts V8 and can meet the tenth.

**Work inside the DOM is already fast in Chromium.** Selecting, walking and building there cost 2 to 7
times less than in Lightpanda. Chromium is the one to match, and matching is the goal.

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
| Launch, load a scripted page, print its DOM, exit | 235 ms | 26.7 ms | 23 ms |
| Load a scripted page in a new context | 74 ms | 3.2 ms | 3.2 ms |
| Crawl 939 pages, 10 at a time, per page | 3.4 ms | 0.45 ms | 0.45 ms |
| Change a class and take a screenshot, 1,000 elements | 50 ms | cannot | 5 ms |
| Change a class and read a box, over CDP | 0.30 ms | 0.11 ms | 0.11 ms |
| Memory, one scripted page | 67 MB | 11.6 MB | 11.6 MB, see above |
| Memory, 10 pages | 432 MB | 35 MB | 43 MB, then 35 |
| Memory, 50 pages | 1,974 MB | 136 MB | 136 MB |
| Build, walk, select, parse 20,000 rows in the page | 37 ms | 119 ms | 37 ms |

**Lightpanda does draw something now.** Since version 1 it has a layout engine and writes PNG files, but
only text: no backgrounds, borders, images or page fonts. So it can't answer our question, and we don't
compare pictures with it.

**Fixed costs on the Mac.** V8 from process start to the end of a small script, with 120 interfaces: 4.9 ms
and 11.1 MB with all of them on the global object, 3.3 ms and 8.7 MB from a startup snapshot, and 2.4 ms and
5.8 MB when each interface is built the first time a script names it. **So we build them on first use and
don't need a snapshot.** V8's memory switches save at most 0.3 MB and are left alone. The first system font
costs 5.8 ms, more than V8, so it is asked for on its own thread, and only when a page uses one.

## Budgets

These are targets, and nothing of ours is measured against them yet. A target that proves wrong is
changed here, with the measurement that showed it.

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
| New context, from the spare worker or a running one | 2.5 ms |
| `evaluate 1`, measured at the socket | 0.06 ms |
| Simple DOM getter from JavaScript | 10 ns |
| Script time of a page | No slower than Chromium |

### Memory

| Part | One context | Each more, up to 25 |
|---|---|---|
| Broker | 1.5 MB | |
| Code and constant data, shared by all processes | 11 MB | |
| V8 | 2.6 MB | 1.5 MB on average |
| Document, styles, fragments, display list of 1,000 elements | 0.22 MB | 0.22 MB |
| Fonts, glyphs, network, thread stacks | 1.5 MB | 0.4 MB |
| **Sum** | **16.8 MB** | **2.1 MB** |

That gives 67 MB for 25 contexts. These are Linux figures, where shared code counts. Footprint on the Mac
leaves shared code out but charges each process about 8 MB before its first page: 5.8 for V8 with a
script, and 1 to 3 for fonts. So on the Mac the number of worker processes decides whether we meet the
goal. A band buffer is not
in the table because it is freed when the picture is done.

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

## Where the time should go, and what we do about it

| Cost | Approach |
|---|---|
| Starting V8 | Only when a page has script or an agent evaluates some, on its own thread, with each interface built when first used |
| Starting system fonts | Only when a page uses one, on its own thread while the page loads |
| Starting anything | A warm spare worker |
| Reading the DOM from script | V8 fast calls that read the node table directly, for the getters a profile shows |
| Matching selectors | Rules bucketed by rightmost id, class or tag; ancestor filter as in Blink; style sharing between like siblings |
| Recomputing after a change | Invalidation sets built from the selectors, so that `.open` touches only what it can affect |
| Layout | Results cached by constraint space. A changed subtree stops at the first ancestor whose result is unchanged |
| Shaping | A cache by word, font and size, as in Blink |
| Painting | Display list pieces kept per stacking context. Only tiles whose content changed are drawn |
| Encoding | PNG bands compressed separately and in parallel. A band that did not change is not compressed again |
| Allocation | Columns that grow and are reused. No allocation per node in style, layout or paint |

## Rules

1. Measure before optimizing, on arm64, in a release build.
2. Every optimization keeps the slow version in tests as its reference.
3. A cache needs a named key, a named event that empties it, and a size limit.
4. Memory that only a command needs is freed when the command ends. An idle page holds its document,
   its results and its script heap, nothing else.
