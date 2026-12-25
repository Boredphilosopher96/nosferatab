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
heap its objects need. Lightpanda, also built on V8, has the same limit. For a page with `H` MB of
live JavaScript heap, among 25 open contexts, the best ratio is about `(24 + H) / (2.6 + H)`:

| JavaScript heap per page | Memory against Chromium |
|---|---|
| Almost none | 9x smaller |
| 2 MB | 5.7x |
| 10 MB, a mid-sized app | 2.7x |
| 40 MB | 1.5x |

So the tenth is a gate for pages with little script. For script-heavy pages the gate is on everything
outside V8's heap, and we publish the total beside it instead of hiding it.

## Baseline

Measured on 2026-12-25 on a Linux x86-64 machine with 4 cores: Playwright's headless Chromium shell,
1280x720, "1,000 elements" being a page of short styled rows with 100 rules. The reference Mac will
give other numbers, and they replace these. Only the ratios are goals.

| What | Chromium | A tenth |
|---|---|---|
| Launch to first screenshot | 115 ms | 11 ms |
| New context with a page | 26 ms | 2.6 ms |
| Load 1,000 elements and take a screenshot | 33 ms | 3.3 ms |
| Change a class and take a screenshot | 17 to 33 ms | 1.7 ms |
| Parse, style and layout alone, 1,000 elements | 3.6 ms | (machinery-free, see above) |
| Style and layout alone, one class change | 0.014 ms | (machinery-free) |
| `nodeType` from JavaScript | 5 ns | (machinery-free) |
| Memory, one page of 1,000 elements | 176 MB | 17.6 MB |
| Memory, 25 contexts with that page | 663 MB | 66 MB |
| Memory per element, 100,000 elements | 2.2 KB | 220 bytes |

Memory is proportional set size: private pages plus a fair share of shared ones.

**Lightpanda** publishes 16 ms against Chrome's 185 ms for a scripted page without rendering, and 123 MB
against 2 GB with 25 processes ([its benchmarks](https://lightpanda.io/docs/core-concepts/benchmarks)).
We have not run it ourselves yet.

**V8 alone**, with 40 interfaces in its startup snapshot:

| What | Uncompressed pointers | Compressed pointers |
|---|---|---|
| Process start to a ready context | 9.4 ms | 9.1 ms |
| Private memory, one process with one isolate | 2.8 MB | 2.6 MB |
| Private memory, 25 isolates in one process | 38 MB | 29 MB |
| Private memory after a script made 20,000 objects | 4.6 MB | 4.0 MB |
| Another context in the same isolate | 0.3 MB | 0.2 MB |

With 300 interfaces in the snapshot instead of 40, another context costs 1.1 MB and 1.4 ms instead of
0.3 MB and 0.4 ms. So interfaces that few pages touch are installed on first use.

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
| Command start to PNG on disk, page without script | 11 ms |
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

That gives 67 MB for 25 contexts, which just meets the goal and leaves no room. A band buffer is not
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
| Starting V8 | Only when a page has script or an agent evaluates some, on its own thread, from a startup snapshot with the common interfaces |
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
