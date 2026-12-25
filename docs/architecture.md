# Architecture

Companions: [agent surface](agent-surface.md), [performance](performance.md),
[work packages](work-packages.md). The interfaces themselves are code: each package's contract file is
named below, and the code wins where this text lags.

## 1. The problem

**An agent changed some CSS. How does it find out, in well under a second, whether the page looks
right?**

Today it starts Chromium. That gives the right pixels, but Chromium is built for a person at a
screen: many processes, a compositor that produces frames nobody looks at, and debug protocols made
for a DevTools window. The agent waits, spends memory per page, and gets a picture without an
explanation.

Lightpanda goes the other way and drops nearly all rendering. It lays out and draws text, but no
backgrounds, borders, images or page fonts. That is fast, and it can't answer the question, because
what it draws is not what a person would see.

So we need Chromium's *result* without Chromium's *machinery*. Everything below follows from that.

## 2. Engine strategy

### What must be the same code, and what only the same answer?

This is the question that decides the design. Take a paragraph on screen and ask of each step: if we
write it again from its description, can we get the identical result?

| Step | Can a rewrite be identical? | Choice |
|---|---|---|
| Running JavaScript | No. Programs depend on every corner, and speed took decades | V8 |
| Glyph shapes, antialiasing, blur, image decoding | No. The result is defined by the code | Skia, CPU backend |
| Choosing and placing glyphs, line-break rules | No. Same reason, plus large data tables | HarfBuzz, ICU |
| Parsing HTML and CSS | Yes. The standards specify every state | Blood |
| Cascade and computed values | Yes. Specified, and checkable value by value | Blood |
| Layout | Yes, if we follow Blink's algorithms and its arithmetic | Blood, ported from Blink |
| Paint order and pixel snapping | Yes, likewise | Blood, ported from Blink |
| DOM, events, scheduling, tooling | Yes | Blood |

The middle group is where Chromium spends memory and time for reasons we don't share, and where our
own design pays off.

### The options

| | A. Embed Chromium's renderer | B. Our engine, Chromium's libraries | C. B, plus Chromium as a safety net |
|---|---|---|---|
| Match on day one | Exact | Almost nothing renders | Almost nothing renders in ours, exact on request |
| Match on supported features | Exact | Boxes exact. Pixels exact where our Skia equals Chromium's | Same as B |
| Match on everything | Exact, always | Never complete. The long tail is years of work | Known gaps are reported, and Chromium can answer them |
| Memory and start-up | Chromium's own. We can trim, not change it | Ours to design | Ours, except when the net is used |
| Debug answers | What DevTools offers | Anything the engine knows | Anything the engine knows |
| Building it | Tens of gigabytes of source; Blink has no supported way to stand alone | Our size | Our size |

**We choose C.** A gives up the reason the project exists. B alone would sometimes be silently wrong,
which is the worst property a testing tool can have. C keeps B's design and makes its gaps visible:

- The engine keeps a **feature ledger** (`nt.base.Ledger`). Unsupported CSS, APIs and media are
  recorded as they are met. Every screenshot says `exact` or lists what may differ.
- `nosferatab compare --reference chromium` runs the same page in an installed Chromium and compares.
  It is optional and off by default.

### How close we will get, and when

| Stage | What matches Chromium |
|---|---|
| Milestone 1 | Static pages with block and inline layout: every box exact, plain fills exact, text exact or with a small, recorded tolerance |
| Wave 2 done | Typical app pages: flex, grid, positioning, web fonts, images, forms, gradients, shadows, transforms |
| Wave 3 done | Most of what component libraries use: tables, SVG icons, transitions, shadow DOM, canvas 2D |
| Not planned | WebGL, WebGPU, video playback, PDF, printing. The ledger reports them |

We give no dates, since we haven't measured our own pace yet. The share of harness fixtures that pass is the
progress figure to trust. Two risks stand out:

- **Skia versions.** The prebuilt Skia is release 158, and the reference is Chromium 161. If text or
  curves differ because of that, we build Skia at Chromium's own revision.
- **Font selection.** Chromium asks CoreText and then applies its own rules. Our text layer must
  apply the same rules, not just call the same API.

### Why software raster?

A GPU is faster at pixels but not at *reading them back*, and reading them back is all we do. CPU
raster also repeats exactly from run to run, starts without a GPU context, and takes less
memory. The reference Chromium runs the same Skia CPU code, so equality is a fair test. If large pages
prove slow, Metal can be added behind the `Raster` service.

## 3. The shape of the system

```mermaid
flowchart LR
  A[Agent or Playwright] -->|MCP, CDP or command line| B
  subgraph B[Broker process]
    P[Protocol front ends] --> R[Router]
  end
  R -->|nt.proto over a socket| W1
  R --> W2
  R --> S
  subgraph W1[Worker: one or more browser contexts]
    direction TB
    M[Page thread per context: page, V8, style, layout] --> RT[Raster threads]
    N[Network thread] --> M
    RT --> E[Encode thread]
  end
  W2[Worker: other contexts]
  S[Spare worker, already warm]
```

**How many contexts should share a process?** A failed bounds check in Blood ends its process, and
`defer` does not run. So in one shared process, one bad page would end every test. But on the Mac a
worker costs about 8 MB before its first page (V8 with a script 5.8, fonts 1 to 3), while one more
context inside it costs about 2.3 MB.

| Estimated memory | 10 contexts | 50 contexts | One crash ends, of 10 |
|---|---|---|---|
| A process each | 80 MB | 400 MB | 1 |
| Six processes | 57 MB | 149 MB | 1 or 2 |
| **Four processes** | **46 MB** | **138 MB** | **2 or 3** |
| One process | 29 MB | 121 MB | All 10 |
| *Chromium, measured* | *432 MB* | *1,974 MB* | |
| *Lightpanda, measured* | *35 MB* | *136 MB* | |

We take four. The broker starts a new worker for each context until four are running, then uses the
least loaded one, and starts more when all have sixteen. So up to four parallel agents are fully
isolated. After a crash the broker answers `crashed` to each context of that worker, with the trap and
the command that caused it, and names the one at fault. `--contexts-per-worker 1` restores full
isolation at the price in the table. These are sums of measured parts, not measurements of our worker.
When those exist, they decide the number.

Inside a worker each context has its own thread and its own V8 isolate, so contexts run in parallel
and one that loops forever does not stop its neighbors. Font data, glyphs and the network cache's
immutable parts are shared. A browser context is what Playwright isolates tests by, so pages within
one context share its isolate. The measured parts are in [performance](performance.md).

**V8 and the system's fonts start late.** A worker starts V8 when a page has script or an agent
evaluates some, and builds each interface when a script first names it. A static page never pays for
it. The first system font costs 5.8 ms, so the text layer asks for it on its own thread while the page
loads, and only if a page uses one. Nothing lists all font families, which costs 12.4 ms.

Until four workers run, the broker keeps one spare with V8 warm, so a new context does not wait.

Milestone 1 runs everything in one process. That works because commands are plain data
(`agent/proto/commands.blood`) from the first day, so moving a page to another process changes who
carries the bytes and nothing else.

### Threads inside a worker

| Thread | Owns | Talks by |
|---|---|---|
| Page, one per context | The page, V8, style, layout, building the display list | Calls |
| Raster, one per performance core, shared by the worker | One band of pixels. Each reads the finished display list, draws a band and compresses it | `PoolTasks`, disjoint slices |
| Network | libcurl's handles | A channel of `nt.net.Event` |
| Encode, only for video | The video encoder | A channel of frames |

**No full frame exists** unless a command compares or records. Drawing and compressing one band at a
time keeps a 1280x720 picture (3.7 MB of pixels) down to one small band per thread, and the data is
still in the processor's cache when the encoder reads it.

Style and layout start single-threaded. JavaScript forces them to be synchronous anyway, pages in
tests are small, and incremental work beats parallel work. If a profile shows a large first layout
dominating, split it by independent subtrees.

## 4. Packages

A package may use only those with a smaller order. `blood check` refuses the rest, since manifests
list dependencies.

| Order | Package | Contract | Job |
|---|---|---|---|
| 1 | `nt.base` | `engine/base/*.blood` | Ids, `Lu` lengths, atoms, feature ledger |
| 2 | `nt.dom` | `engine/dom/doc.blood` | Document tree and its change log |
| 2 | `nt.text` | `engine/text/shaper.blood` | Font matching, shaping cache, line breaks |
| 2 | `nt.net` | `engine/net/types.blood` | URLs, cache, cookies, interception, request log |
| 2 | `nt.proto` | `agent/proto/commands.blood`, `results.blood` | Commands and results |
| 3 | `nt.html` | `engine/html/parser.blood` | Bytes to document |
| 3 | `nt.css` | `engine/css/values.blood` | Style sheets, selectors, value types |
| 3 | `nt.capture`, `nt.cdp`, `nt.mcp` | in each | PNG, video, compare; protocol servers |
| 4 | `nt.style` | `engine/style/computed.blood` | Cascade, computed styles, invalidation |
| 5 | `nt.layout` | `engine/layout/fragment.blood` | Styles to a fragment tree |
| 6 | `nt.paint` | `engine/paint/ops.blood` | Fragments to a display list |
| 7 | `nt.page` | `engine/page/page.blood` | One page: what is stale, frames, input, readiness |
| 8 | `nt.script` | `engine/script/js.blood` | Bindings, event loop, web APIs |
| 9 | `nt.inspect` | `engine/inspect/inspect.blood` | Answers for agents |
| 10 | `nt.driver` | `agent/driver/browser.blood` | Holds the open pages of one context and runs commands on them |
| 11 | `nosferatab` | `app/main.blood` | Broker, workers, command line |

The front ends `nt.cdp` and `nt.mcp` only translate: bytes in, commands out, replies in, bytes out.
They can't name `nt.driver`; `app` connects the two, and later the broker does. `Browser.submit` never
waits, and `Browser.turn` does one piece of work, so a page that is loading holds up no other.

`native/*` implements the services `Js`, `Raster`, `Shaper` and `Fetcher`, and only `app` connects
the two. So every engine package builds and tests on Linux with pure Blood layers, such as
`Shaper.Boxes`, whose characters are all squares. Expected layouts can then be worked out by hand.

The calls between the stages, in the order a page makes them:

| Stage | Call | File |
|---|---|---|
| Parse | `nt.html.Parser.step` | `engine/html` |
| Style | `nt.style.Styles.put_sheet`, `update` | `engine/style/styles.blood` |
| Layout | `nt.layout.layout_page` | `engine/layout/page.blood` |
| Paint | `nt.paint.paint_page`, `raster_page` | `engine/paint/page.blood` |
| Frame | `nt.page.Page.update`, or `bring_to` for only part of it | `engine/page/page.blood` |
| Load | `nt.page.Page.begin`, `advance`, `pump`; driven by `nt.script` | `engine/page/load.blood` |

### From bytes to pixels

```mermaid
flowchart LR
  bytes -->|nt.html| doc[Document]
  sheets -->|nt.css| rules
  doc --> style
  rules --> style[Computed styles]
  style -->|nt.layout| frag[Fragments]
  frag -->|nt.paint| list[Display list]
  list -->|Raster| tiles[Pixels]
  js[JavaScript] <-->|nt.script| doc
  doc -.change log.-> style
```

### Device pixels

**At a device pixel ratio of 2, where does a 0.5 px border go?** Two answers are possible. Style can
multiply every length by the ratio, so that boxes snap to real pixels and the border is one pixel
wide. Or layout can work in CSS px and only the raster scales by 2, so that boxes snap to whole CSS px
and the border is two pixels wide.

Chromium does both. A window on a real 2x display multiplies first. Under
`Emulation.setDeviceMetricsOverride`, which Playwright and Puppeteer use for `deviceScaleFactor`, it
lays out in CSS px and scales the raster. Our references are made that way, and 17 of the 20 fixtures
with a 2x variant have the same boxes at both ratios. In one of the others `srcset` picks another
image. In the other two some form controls, or the lines around them, differ by 1 to 6 px; why is not
known yet.

So every length from style to the display list is in CSS px, and `raster_page` takes the ratio as its
scale. Besides the raster, the ratio matters only to media queries, `devicePixelRatio` and the choice
of an image from `srcset`. A change of ratio alone needs no new layout. We don't match a Chromium
started with `--force-device-scale-factor` or run on a real 2x display, where fractional sizes snap
differently.

**Out-of-flow boxes come last.** An absolutely positioned box can't move anything in flow, but it needs
the finished size of its containing block. So layout of the flow only leaves a placeholder at its
static position (`Work.put_positioned`), and one walk afterwards sizes and places each box
(`engine/layout/positioned.blood`). Its fragment is a child of its containing block, after the other
children. `Fragment.order` keeps the document order that painting needs.

**Scrolling needs no layout.** Layout ends with a list of scroll containers and how far each can move
(`engine/layout/scroll.blood`). Scrolling one moves the fragments right below it, so painting, hit
testing and geometry read final positions and know nothing of offsets. The viewport is the exception:
its content stays at its place in the document and the window moves over it, because a full page
picture and a scrolled one are then the same drawing. Fixed boxes move along with the window. Sticky
boxes are placed again after each scroll.

Each arrow is a function from one immutable input to one output, plus a cache. The change log is what
makes the second frame cheap: a changed class gives a set of elements whose style may differ, their
new styles give a `Damage`, and the damage says which arrows run again.

## 5. Memory

### How do you build a tree without pointers?

A DOM is a graph: parents, children, siblings, styles, layout objects and JavaScript wrappers all
refer to each other. Blink solves this with a garbage-collected C++ heap. Blood has single ownership
and no shared references, which looks like an obstacle and turns out to be a better answer.

**One owner per table, 32-bit ids for every reference.** `Doc` owns a `Vec` of 32-byte node records.
A reference is an index.

- An id is half a pointer, and neighbors in the tree are often neighbors in memory.
- Freeing a page frees a few large buffers. Nothing is traced.
- Ids can go stale. Inside one step they can't, because slots are freed only after the change log is
  drained. Across steps, code holds a `NodeRef`, whose generation is checked.

**Trees inside trees.** Template contents and shadow roots are separate trees that point to their host
element, and the host points back. Plain walks (`next_in`, `next_after`) never cross that link, so
style and layout follow it on purpose. Whatever is about lifetime does cross it: `free`,
`has_wrapper`, the cycle check in `insert`, and `group_root`, the node that names a wrapper group.

Styles use the same idea. A `Style` is eight ids of interned groups, so equal groups exist once, and
comparing two styles is comparing eight numbers.

### Who keeps a node alive?

A script can hold a detached node, and the node can hold a listener that refers back to the script's
objects. If V8 and Blood each hold a strong reference, nothing is ever freed. If either is weak,
something is freed too early.

The fix is to let one side decide. **V8 decides.** Each tree has one anchor object in V8. Every
wrapper points to the anchor of its tree, and the anchor points to all wrappers. So a tree's wrappers
live and die together, listeners and closures included, and V8's collector sees every cycle.

- The anchor of the document's tree is held by the global object.
- Attaching or detaching a subtree moves its wrappers to the other anchor (`Js.regroup`).
- Listeners hang on the wrapper they were added to (`Js.keep_on`), never on a root handle
  (`Js.keep`). A root would keep a detached tree alive through its own listener.
- Events, lists and other objects that are not nodes work the same way without an anchor: V8 reports
  a dead wrapper, and Blood frees the row (`Js.take_dead_objects`).
- When an anchor dies, V8 queues the tree's root, and Blood frees it later (`Js.take_dead`).
- A detached tree that no script ever touched has no wrapper and is freed at once.

## 6. Crossing into C

### The rule

**Never hold the page while JavaScript can run.** `node.click()` runs listeners, and listeners call
the DOM again. If Blood still held the page, that second call would find it taken. So a binding takes
the page, works, puts it back, and only then runs what the work caused.

```mermaid
sequenceDiagram
  participant JS as V8
  participant C as C++ shim
  participant H as nt.script
  participant P as Page
  JS->>C: parent.appendChild(script)
  C->>H: host_call(op, this, args)
  H->>P: take, insert, put back
  Note over P: the change log says a script was inserted
  H->>C: run(script)
  C->>JS: nested call, may use the DOM freely
  H->>C: ret_value(child)
  C->>JS: returns
```

The package order helps to enforce it. `nt.page` can't run JavaScript, because it can't name
`nt.script`. It queues a `Task` instead. If someone gets it wrong, `Handle.with` answers `None`
instead of corrupting memory.

### The rest of the boundary

| Topic | Decision |
|---|---|
| Bindings | A table of interfaces and members, one C++ callback, one Blood `match`. No C++ per method. Hot getters read the node table through a V8 fast call: 7 ns against 10 for a plain callback, before the page handle's 20 |
| Strings | UTF-8 in Blood. ASCII, the common case, copies straight into V8. A lone surrogate becomes U+FFFD and is recorded in the ledger |
| Offsets | The DOM counts UTF-16 units, so bindings convert. ASCII text needs no conversion |
| Page handle | A `u64` from `std.hot`, checked for type, thread and reuse. It costs about 20 ns a call on our Linux test machine |
| Skia | One call per tile with the whole display list as bytes. No call per shape |
| Fonts and images | Skia and HarfBuzz own them. Blood holds ids |
| TLS and HTTP | macOS's own libcurl with the system's trust store. Blood's TLS is unaudited, so page traffic never uses it |
| Memory | Whoever allocates frees. Buffers are lent for one call |
| Unsafe | `std.Unsafe` only in `native/*`, C and C++ only there too |
| Assembly | `native/asm`, arm64, C calling convention. Each routine has a Blood version that tests compare it with, and a benchmark that justifies it |

**Where assembly may pay:** scanning HTML and CSS bytes, comparing images, PNG filters, and pixel
format conversion. Try Blood's `std.simd` first. V8 and Skia already carry their own.

## 7. Correctness

Order of authority: the pinned Chromium, then the standard, then our taste.

1. **Port, don't invent.** Layout and paint follow the Blink files named in the work packages, with
   `LayoutUnit` arithmetic and the same rounding at the same points. Two correct layouts that round
   differently are one pixel apart, and one pixel is a failed comparison.
2. **Compare structure before pixels.** The harness checks computed styles, then boxes, then pixels.
   The first level that differs is where the bug is.
3. **A tolerance is a debt.** Each one names its reason in the harness.

## 8. Safety

Pages under test are mostly the user's own, but they load third-party code, so treat them as hostile.

- Workers run in a macOS sandbox: network, their socket, fonts and the output folder.
- Page-derived keys use `std.SecureMap`. Nesting, node counts and list lengths have limits.
- Arithmetic on page data saturates (`Lu`) or wraps on purpose. An overflow trap ends the worker.
- V8 comes prebuilt with pointer compression, as in Chromium, and without its own sandbox. The
  process boundary is the defense. A hostile page can therefore reach the other contexts of its
  worker, so contexts that must not trust each other need `--contexts-per-worker 1`.
- Blood is pre-alpha with known gaps in its ownership checker. CI pins one version, and the risky
  pieces, parsers and the page handle, get fuzz tests.

## 9. How to think about changes here

Ask these in order. They settle most arguments.

1. **Must it be the same code as Chromium, or only give the same answer?** If the same code, wrap it.
   If the same answer, port it.
2. **Who owns this data, and for how long?** If the answer has an "or" in it, use an id.
3. **Can JavaScript run in the middle?** If yes, split the step in two.
4. **What happens on the second frame?** A design that is fast once and rebuilds everything on a
   hover is slow, because agents mostly make small changes to a loaded page.
5. **What will an agent see when this is missing?** A ledger entry is acceptable. A wrong pixel
   without one is not.
