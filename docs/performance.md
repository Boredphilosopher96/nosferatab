# Performance

## The problem

**Fast at what?** An agent's loop is: change, load or update, look, decide. Its engine time is one
start, a few loads, and many small updates with a look after each. So the numbers that matter are the
*second* frame and the *cost of one more page*, not a throughput score.

## Budgets

These are targets. Nothing has been measured yet. Each is checked on the same Mac as the pinned
Chromium headless shell, by `harness`, and a target that proves wrong is changed here with the
measurement that showed it.

| What | Target | How it is measured |
|---|---|---|
| Command start to PNG on disk, small local page | 80 ms | `capture`, whole process, median of 20 |
| New context on a running broker | 10 ms | Request to first command accepted |
| First frame, 1,000 elements, 100 rules | 8 ms | Parse, style, layout and paint, without script |
| Class change to pixels, same page | 3 ms | `evaluate` to finished raster |
| Style and layout for one changed element | 0.3 ms | Stage times |
| Raster, 1280x720 | 4 ms | `Raster.replay`, all tiles |
| PNG, 1280x720 | 5 ms | `nt.capture` |
| CDP or MCP round trip without page work | 0.2 ms | `evaluate 1` |
| Simple DOM getter from JavaScript | 50 ns | Loop of 10 million |
| Idle worker with a blank page | 40 MB | Physical footprint |
| Added per 1,000 elements | 1 MB | Footprint, 100,000 elements |

**The overall gate:** at every milestone, faster and smaller than headless Chromium on each harness
benchmark. A benchmark where we lose is a bug.

## Measuring

- **Time:** `blood bench` for one package, `harness` for the whole browser. Compare ratios with
  Chromium on one machine. Shared CI runners are too noisy for absolute times, so there we gate on
  instruction and allocation counts (`blood profile --compare`), which repeat.
- **Memory:** physical footprint (`task_info`), summed over all processes, for Chromium too. Resident
  size counts shared pages twice.
- **In the product:** stage times are always on, since a clock read per stage costs nothing. `perf`
  reports the same figures to agents.

## Where the time should go, and what we do about it

| Cost | Approach |
|---|---|
| Starting V8 | A startup snapshot with our interfaces already installed |
| Starting anything | A warm spare worker |
| Matching selectors | Rules bucketed by rightmost id, class or tag; ancestor filter as in Blink; style sharing between like siblings |
| Recomputing after a change | Invalidation sets built from the selectors, so that `.open` touches only what it can affect |
| Layout | Results cached by constraint space. A changed subtree stops at the first ancestor whose result is unchanged |
| Shaping | A cache by word, font and size, as in Blink |
| Painting | Display list pieces kept per stacking context. Only tiles whose content changed are drawn |
| Allocation | Columns that grow and are reused. No allocation per node in style, layout or paint |

## Rules

1. Measure before optimizing, on arm64, in a release build.
2. Every optimization keeps the slow version in tests as its reference.
3. A cache needs a named key, a named event that empties it, and a size limit.
