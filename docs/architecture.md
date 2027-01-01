# Architecture

Why the engine is built this way and what each decision costs. Each package's contract file is named in
[section 4](#4-packages); the code wins where this text lags. Companions: [agent surface](agent-surface.md),
[sign-ins](sign-ins.md), [performance](performance.md).

## 1. The problem

An agent changed some CSS and must know, in well under a second, whether the page looks right. Chromium gives the right
pixels through machinery built for a person at a screen: many processes, a compositor for frames nobody sees, and a
picture without a reason. Lightpanda skips most rendering, so its pictures aren't what a person sees. We need Chromium's
*result* without its *machinery*.

## 2. Engine strategy

For each step, can a rewrite give the identical result?

| Step | Identical by rewrite? | Choice |
|---|---|---|
| Running JavaScript | No. Programs depend on every corner | V8 |
| Glyph shapes, antialiasing, blur, image decoding | No. The code defines the result | Skia, CPU backend |
| Choosing and placing glyphs, line breaks | No. Same, plus large data tables | HarfBuzz, ICU |
| Parsing HTML and CSS, cascade | Yes. Specified state by state | Blood |
| Layout, paint order, pixel snapping | Yes, if we port Blink's algorithms and arithmetic | Blood, ported from Blink |
| DOM, events, scheduling, tooling | Yes | Blood |

Embedding Chromium's renderer would give up speed, memory and explanations; our own engine alone would sometimes be
silently wrong. So we build our own and make its gaps visible: the **feature ledger** (`nt.base.Ledger`) records
unsupported CSS, APIs and media as met, so every screenshot says `exact` or lists what may differ, and
`compare --reference chromium` runs the page in Chromium on request.

Two risks to watch: Skia must be built from the reference Chromium's commit and settings (`native/deps/skia`; move
`lock.txt` and `config.h` with the pin), and font selection must apply Chromium's rules on top of CoreText, not just call
the same API.

**CPU raster:** a GPU is fast at pixels but slow at reading them back, which is all we do. CPU raster repeats exactly,
needs no GPU context, uses less memory, and is the same Skia code the reference runs. Metal can go behind `Raster` later.

## 3. The shape of the system

```mermaid
flowchart LR
  A[Agent or Playwright] -->|MCP, CDP or command line| B
  subgraph P[One process]
    direction LR
    B[Front door: protocols, router, watchdog] -->|nt.proto| L1
    B --> L2
    subgraph L1[Lane: thread and V8 isolate]
      direction TB
      C1[Context] ~~~ C2[Context]
    end
    subgraph L2[Lane]
      C3[Context]
    end
    L1 --> RT[Raster threads]
    L2 --> RT
    RT --> K[Sinks: PNG, JPEG, video]
    N[Network thread] --> L1
    N --> L2
    F[Fonts, glyphs, style sheet cache: shared]
  end
```

### Lanes

A V8 isolate costs 1.7 to 2.0 MB and a context in one about 0.3 MB, so pages can't each have a process or even an
isolate. A **lane** is one thread with one isolate and up to 64 contexts. Contexts never move between lanes, since V8
objects can't cross isolates. A new context goes to an idle lane with room that took none in the last 10 ms, else a
new lane (up to one per performance core), else the least loaded one. Empty lanes end after a second, except the first.

| Isolation | What a context has to itself | 10 contexts | 50 contexts | A page stuck in a loop stalls |
|---|---|---|---|---|
| **`shared`, the only one built** | Its page and its JavaScript globals | **16 MB** | **56 MB** | The other pages of its lane |
| `process`, rejected | Process, thread, isolate | 83 MB | 415 MB | Nobody |
| `thread`, rejected | Thread, isolate | 27 MB | 113 MB | Nobody |
| *Chromium, measured* | *Process, partly shared* | *432 MB* | *1,974 MB* | |

**Pages opened by pages** (`window.open`, `target`, forms) stay in the same context, lane and isolate. Each context has
16,384 page numbers of its own above `0x8000_0000` (`own_pages` in `app/lane.blood`) so the browser can number them
mid-script; the front end hears `Opened`. CDP clients get them `held` until `Release`, so routes and init scripts are in
place first. Windows see each other through `nt.script.Windows`; another page's window is an `OtherWindow` that refuses
across origins. At most 256 pages per browser.

**Downloads** become a `Download` of the `Browser` once headers say Chromium would save the answer
(`nt.net.Head.is_file`), and outlive their page. `nt.net.file_name` strips anything that could lead elsewhere. Without
`Browser.setDownloadBehavior` nothing is written.

### Who reads the sockets

Ten lanes share one port, and a dispatch thread would cost every command two thread switches (10 to 50 µs each, against
about 200 µs for a whole evaluation). So in `app/hub.blood` what lanes share sits behind one lock, and whichever thread
holds the `Door` waits on the sockets: an idle lane, or after 0.3 ms of nobody looking, the **porter**, a thread without
pages. So commands are answered while every lane runs a long script. `tools/lanes-test.mjs` runs twelve agents at once.

**Dialogs.** `alert` stops the script mid-way, so its lane sleeps right there (`app/desk.blood`) and another thread at the
door brings the answer. Meanwhile **the lane's other contexts wait**, unlike Chromium: a test that opens a dialog in one
context and works in another of the same lane can hang. Without a driver that enabled `Page`, and over MCP, dialogs
close at once; an agent gives its yes before the action (`accept`).

### What if one page misbehaves?

| A page | What happens | Neighbors in the lane |
|---|---|---|
| Trips a failed check in our Blood code | The command answers `crashed` with the trap. The context is closed | Go on |
| Loops forever | In `mcp` a watchdog stops the script after 15 s of real time without a pause, or after `--script-limit`. Under Playwright and `serve` it runs on, as in Chromium | Wait; reported as `stalled_ms`, not counted against their timeouts |
| Fills the JavaScript heap | Limit raised once, script stopped, context closed | Go on, unless memory isn't returned; then the lane ends |
| Opens a dialog, or stops at a breakpoint | Its lane waits | Wait |
| Crashes V8 or Skia, or overflows the native stack | The process ends | End too |

The last row is the price of one process. `exclusive` gives one context its own lane, for timing a page.

**One trap, one context.** In a library, Blood catches a failed check at the exported function, which returns zero; 200
of 200 traps were caught, also in the thread pool and under C callbacks. So `tools/build.sh` links a small C `main` with
Blood built as a library, and every turn of a context is an exported call (`program/calls.blood`). `defer` doesn't run,
so the call's memory leaks; the page is marked broken, and a process that leaked 64 MB is replaced when its last context
closes. `chrome://crash` trips a check; `tools/crash-test.mjs` uses it. A program from plain `blood build` ends at the
first trap.

**The watchdog** (`nt_v8_watch.cc`) interrupts an isolate whose enter/leave counter stays odd past the limit; page time
then jumps by the limit. With virtual time, after 4,000 clock reads in one task each further read advances page time by
0.1 ms, so `while (performance.now() < end);` ends, the same way every run.

### Starting late, compiling early

- V8 starts only when a page has script or an agent evaluates some; each interface is built when a script first names
  it. The first system font loads on its own thread, only if used. Nothing lists all font families (18 ms on a Mac).
- An idle lane keeps one finished blank page ready, and collects garbage then.
- Style sheets are parsed once for all lanes, scripts compiled once per lane.
- Other threads (up to 6, `nt_v8_ahead.cc`) compile script files of 16 kB or more as they arrive, longest first; the
  lane compiles itself whatever a script needs before they finish. 12 files with 4 MB load 60 ms faster on 4 cores.
  They also compile the modules of a bundle (`Text::is_module`), which nearly all run at once: Superset's first page
  is ready 5% sooner. Drivers hear that a script's request ended when it is compiled, as from Chromium.

### Threads

| Thread | Owns |
|---|---|
| Porter | The sockets while lanes work |
| Lane, up to 64 contexts | Their pages, V8, style, layout, display lists |
| Compiler, up to 6, only while there is work | One script each |
| Raster, one per performance core, shared | One strip of pixels from a finished display list, handed to a sink |
| Network, one per lane that uses it | Requests in flight while the lane is busy for 4 ms; otherwise the lane reads its own answers |

**Network.** The lane reads answers itself (on `nt.poll`, over epoll and kqueue) because a hand-off costs two thread
switches and a shop page has seven answers. Same-machine plain HTTP/1.1 goes through `native/tls/nt_http.c`, saving about
130,000 instructions per request; everything else (TLS, other hosts, WebSocket, proxies) through libcurl, loaded only
when needed. We decompress ourselves (`native/tls/nt_unpack.cc`), with Chromium's Brotli and Zstandard decoders, since
macOS's libcurl lacks them. Pieces are always taken from libcurl and the socket paused after, because
`CURL_WRITEFUNC_PAUSE` loses the piece if the server closes meanwhile.

`nt_net.c` decides itself what goes out when, since libcurl knows no order. Each server has one line, sorted by
`Request.rank`; six HTTP/1.1 connections or one HTTP/2 connection serve it. A request only waits in line until
`Fetcher.flush` or `poll`, so that those of one step share a packet. `Fetcher.warm` connects without a request, for
`preconnect` and for the connections that a page on an HTTP/1.1 server will need. A 103 arrives as `Event.Hinted`.
macOS's libcurl can't do the last two, and pages load without them there.

### Workers

A worker shares no objects with its page: its own scope, loop, timers and requests (`nt.script.Host`), talking by
letters of serialized bytes and moved buffers through a channel behind a lock. Moving a `MessagePort` changes only its
inbox, so no message is lost in transit. Network and storage are the page's, behind locks.

With virtual time a worker runs in its page's lane, taking turns, so runs repeat; the clock jumps only when page and
workers all wait. In real time, as under Playwright, it gets its own thread (`app/crew.blood`, 3 MB per worker). So with
virtual time a computing worker blocks its page, `Atomics.wait` throws, and `terminate()` on an endless loop is left to
the watchdog.

**Service workers** live in a per-context *fleet* (`engine/script/fleet.blood`) that runs a step whenever any page gets a
turn, so "the page has settled" includes them. They live until the last page of their origin closes; a profile keeps
caches but not registrations. Without one, a request pays one check. With one, the session (`engine/net/handed.blood`)
keeps the request throughout, so pages can't tell a worker's answer from the network's.

**Shared workers** are found in the lane (`engine/script/shared.blood`), **`BroadcastChannel`** listeners in the `Air`,
behind a lock (`engine/script/broadcast.blood`), since workers on any thread look there.

### Frames: pictures, video and live view

There is no full frame: a 1280x720 RGBA frame is 3.7 MB and a recorder would copy it twice. Raster threads draw strips
(heights and offsets multiples of 16) and lend them to a **sink**:

| Sink | What it does with a strip | What it keeps |
|---|---|---|
| PNG | Compresses it as its own block | Compressed strips, with a hash of each, until the browser rests |
| Video | Converts its 256x64 px cells to NV12 in the recording's copy | That copy and two or three 1.4 MB pixel buffers, only while recording |
| JPEG, for CDP's screencast | Compresses the changed runs of about 128x16 px | Compressed strips, with a hash of each run |
| Compare | Compares it with the baseline's rows | The differences |

- **Only changed parts are drawn and compressed.** Each cell hashes the operations that touch it, including what other
  parts affect it (`engine/paint/strips.blood`, `List.settle`); equal hashes reuse the old bytes, all equal means no new
  frame. Each cell is drawn on its own canvas, because Skia smooths curves differently near a canvas edge and a cell's
  pixels must depend only on page state.
- **Layers as Chromium's compositor has them:** sticky, fixed and scrolled content, and boxes with a running transform,
  opacity or filter animation, get their own tiles (`engine/paint/sheets.blood`).
- **Frames follow page time**, at most `fps` per second of it, so a resting page costs nothing and virtual-time video plays
  at the right speed. Encoding is asynchronous: up to 3 MB may wait (12 MB while the encoder starts); beyond that a frame
  is skipped and counted, except in virtual time, where page time waits instead.
- A recording stores a hash of each changed 64x64 cell in MP4 `uuid` boxes, so two recordings compare without decoding
  (`agent/capture/reel_compare.blood`).

### Time and motion

Page time is the only input. `Page.set_time(ms)` moves the timeline, and `nt.style` derives every transition and
animation from time alone, so the same times give the same pictures and a resting page costs nothing. A frame runs only
when a script asked, a moving style changed, or an animation event has a listener. In a frame: timeline, events,
`requestAnimationFrame` callbacks, then styles. Frame order against tasks follows Chromium (`order` in
`engine/script/loop_tests.blood`). Animated values are a final cascade step on top of the cached style; `Styles.sweep`
frees stale styles after 2048.

- **Scroll-driven animations** read a snapshot taken after each frame's layout (`Page.follow_lines`), retried at most
  three times if it moves boxes. A page without them pays one comparison per frame.
- **View transitions** paint each old participant into a kept picture (`Raster.keep_picture`); the new state is painted
  live (`PLANE_CAPTURED`). The `::view-transition` tree is ordinary pseudo-elements.
- **Navigation** has one history per page and its frames (`joint_history.blood`); every way of leaving a document goes
  through the Navigation API, compiled only when a page touches `navigation`.

### Style

`insertRule` parses only the new rule, and text appended to a `<style>` is parsed when next needed. A list of sheets is
filed once into one index (`Rules`, `engine/style/rules.blood`), so matching cost doesn't grow with the number of sheets.
Custom properties are layered over the parent's table, so a root variable change restyles only elements that used it.
Alike elements are matched once per kind (`kinds.blood`). Style and layout are single-threaded: scripts force them
synchronous, and incremental beats parallel; split by subtree only if a profile shows a large first layout dominating.

**Slow pictures.** A tile draws everything its pixels depend on, so nested wide blurs multiply work. `Raster.open_drawing`
totals filter work first: above about 3 s, bands of 1024 rows are drawn once and shared, then blurs are shortened. The
30 s limit (`--timeout`) is checked between operations, since nothing can stop Skia within one.

## 4. Packages

A package may use only those with a smaller order; `blood check` refuses the rest.

| Order | Package | Contract | Job |
|---|---|---|---|
| 1 | `nt.base` | `engine/base/*.blood` | Ids, `Lu` lengths, atoms, feature ledger |
| 1 | `nt.coding` | `engine/coding/legacy.blood` | Text in the encodings older than UTF-8, both ways. The tables come from `tools/gen-encodings.mjs` |
| 2 | `nt.dom` | `engine/dom/doc.blood` | Document tree and its change log |
| 2 | `nt.text` | `engine/text/shaper.blood` | Font matching, shaping cache, line breaks |
| 2 | `nt.image` | `engine/image/images.blood` | Image headers, `srcset`, and which image an element shows |
| 2 | `nt.net` | `engine/net/types.blood`, `engine/net/session.blood` | URLs, cookies, redirects, cross-origin rules, WebSocket, interception, request log, `blob:` addresses. One `Session` per browser context; its pages share it through a `SessionRef`, and each takes only the news for its own number. A session can hold several contexts, each with its own cookies and HTTP cache, for drivers that open many. The cache is in memory, keyed by site and address, holds 50 MB and goes with its context. It asks about answers without a lifetime each time, where Chromium guesses one, so an edited file never looks old. The contexts of a browser also share a list of the files that documents needed, only their addresses, to ask for them sooner (`engine/net/ahead.blood`). Passwords for Basic and Digest come from the address, from `Session.set_login`, or from what the server has taken before. The log and the notes never show them |
| 2 | `nt.proto` | `agent/proto/commands.blood`, `results.blood` | Commands and results |
| 2 | `nt.svg` | `engine/svg/path.blood` | SVG attributes: path data, transforms, view boxes |
| 3 | `nt.html` | `engine/html/parser.blood` | Bytes to document |
| 3 | `nt.css` | `engine/css/values.blood` | Style sheets, selectors, value types |
| 3 | `nt.capture`, `nt.cdp`, `nt.mcp` | in each | PNG, video, compare; protocol servers |
| 3 | `nt.canvas` | `engine/canvas/context.blood` | What 2D contexts are set to and have recorded |
| 3 | `nt.vault` | `engine/vault/vault.blood` | Secrets and profiles on disk, and the stand-ins that pages get in place of passwords |
| 4 | `nt.style` | `engine/style/computed.blood` | Cascade, computed styles, invalidation |
| 5 | `nt.layout` | `engine/layout/fragment.blood` | Styles to a fragment tree |
| 6 | `nt.paint` | `engine/paint/ops.blood` | Fragments to a display list |
| 7 | `nt.page` | `engine/page/page.blood` | One page: what is stale, frames, input, readiness, and the pictures of the documents in its `iframe` elements |
| 7 | `nt.edit` | `engine/edit/work.blood` | Changes of text that can be edited: typing, deleting, pasting and the commands of `execCommand`, ported from Blink's `core/editing/commands`. It names `nt.page` and knows no JavaScript; `nt.script` fires the events around it |
| 8 | `nt.script` | `engine/script/js.blood` | Bindings, event loop, web APIs. The document in an `iframe` is a `Host` of its own with its own page and realm, on the runtime of the page around it (`subframes.blood`). The outermost page runs the turns of all of them and hands input down (`frame_input.blood`). Windows of one origin share their objects, and another origin gets a stand-in (`windows.blood`). They all live in one process, so this keeps to Chromium's rules but is no process boundary |
| 9 | `nt.inspect` | `engine/inspect/inspect.blood` | Answers for agents, and source maps |
| 10 | `nt.driver` | `agent/driver/browser.blood` | Holds the open pages of one context and runs commands on them. For the React component of an element it joins what the page's script tells (`nt.script.components_of`) with source maps, which it fetches itself ([why](agent-surface.md#which-file-should-it-edit)) |
| 10 | `nt.affected` | `agent/affected/decide.blood` | Whether a test would only repeat its last run ([how](affected-tests.md)) |
| 11 | `nosferatab` | `app/run.blood` | Front door, lanes, command line |
| 12 | `nosferatab.program` | `program/main.blood` | The executable: real layers, and what V8 and the lanes call through C |
| 12 | `nosferatab.tests` | `tests/host_tests.blood` | Tests of the whole browser with stand-ins |

`nt.cdp` and `nt.mcp` only translate bytes to commands and back; they can't name `nt.driver`, and `app` connects them.
What one step of `act` or of a [script](agent-surface.md#many-things-in-one-call) means is in `agent/proto/steps.blood`, so both read it the same way.
`Browser.submit` never waits and `Browser.turn` does one piece of work, so a loading page holds up no other. A command
queues behind the tasks its page already has ready (`nt.script.line_up`), as in Chromium.

`native/*` implements the services `Js`, `Raster`, `Shaper` and `Fetcher`, connected only by `app` and `program`. So every
engine package tests on Linux with pure-Blood layers, such as `Shaper.Boxes`, whose glyphs are squares.

| Stage | Call | File |
|---|---|---|
| Parse | `nt.html.Parser.step` | `engine/html` |
| Style | `nt.style.Styles.put_sheet`, `update` | `engine/style/styles.blood` |
| Layout | `nt.layout.layout_page` | `engine/layout/page.blood` |
| Paint | `nt.paint.paint_page`, `raster_page` | `engine/paint/page.blood` |
| Frame | `nt.page.Page.update`, or `bring_to` for only part of it | `engine/page/page.blood` |
| Load | `nt.page.Page.begin`, `advance`, `pump`; driven by `nt.script` | `engine/page/load.blood` |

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

Each arrow is a function of one immutable input plus a cache. The change log makes the second frame cheap: a changed
class yields the elements whose style may differ, their new styles a `Damage`, and the damage which arrows rerun.

### Images, canvas, WebGL

- **Images.** Files are kept once for all pages; pixels are decoded while drawing, at about the drawn size, and up to
  32 MB stay until two seconds without drawing. Animated images derive their frame from page time
  (`engine/image/moving.blood`), each frame with its own image id.
- **Canvas.** A 2D context records calls as a list, as Blink does, and Skia replays it onto the bitmap only when pixels are
  needed: a picture, `getImageData`, `drawImage` from it, or a list past 8 MB. Calls that return nothing (`~` in
  `canvas_table.blood`) are queued in C++ and cross into Blood together, since each crossing costs more than a `lineTo`.
  Bitmaps use Skia's native byte order, because Chromium's canvases go through Skia's older code, which rounds
  differently. A worker's canvas reaches the page as a copied bitmap that replaces any the page hasn't taken. V8 is told
  bitmap weight (`tell_weight`, `nt_v8_weigh`), or it would collect too late. Missing: `url()` in `filter`, WebP output,
  most font properties. Of a canvas drawn on another, only the part that isn't clear is drawn (`reach` in
  `nt_sk_canvas.cc`): libraries keep each shape on a canvas of at least 256 x 256. `getImageData` and `putImageData` copy
  between the bitmap and V8's memory without a stop (`nt.paint.Room`).
- **WebGL** uses Chromium's own CPU path: ANGLE over SwiftShader, built from the pinned commits (`native/deps/gl`), linked
  in (the Keychain trusts the program's signature) but not started before a page's first context. Calls are checked words
  in a buffer read by WebGL's thread (`nt_sk_gl.cc`), so that side could move to its own process later; today a flaw in
  ANGLE or SwiftShader is a flaw of the page process, and `--no-webgl` closes it. Limits: 16 contexts per page, 2 GB in
  all, 256 MB of queued calls, 4 MB per shader; a call over 30 s or a list over 60 s ends WebGL for the process.
  Drawing that a later frame clears before anyone looked is checked but not done (`nt_sk_gl_unseen.h`): calls that read
  or keep pixels count as looking. When frames come faster than they are drawn, WebGL's thread waits up to 25 ms for the
  next one, unless somebody waits for this one.

### Parsing details

- **Streamed documents** run scripts as they arrive, as in Chromium (`Ask.stream`, `Page.expect_rest`).
- **`setHTML`, `setHTMLUnsafe` and streams** are one parser with a `nt.html.Treatment`. The sanitizer works on the tree,
  never on text, so dropped content never loads. Trusted types: `Page.requires_trust`; `m` and `M` member letters pass
  the object itself.

### Layout details

- **Device pixels.** Every length is CSS px; `raster_page` scales by the ratio, as Chromium does under
  `Emulation.setDeviceMetricsOverride` (Playwright's `deviceScaleFactor`). We don't match `--force-device-scale-factor`.
- **Out-of-flow boxes** are placed in one walk after flow layout (`engine/layout/positioned.blood`). **CSS anchors** are
  resolved on the same walk (`engine/layout/anchored.blood`); scrolling an anchor relays out only anchored boxes. Pages
  without anchors pay one check (`Styles.anchor_use`).
- **Tables** keep grid, column backgrounds and winning collapsed borders in `Tree.tables`.
- **Columns** are laid out as one long strip a column wide (`Work.strip`), cut into columns at the end (`slice.blood`);
  flex, grid and tables are cut afterwards by row (`pages.blood`). Balancing searches heights, reusing first-pass boxes.
- **Vertical text** is laid out as horizontal on turned styles (`turn_boxes`) and turned back when fragments are written,
  so nothing after layout needs a second case.
- **Scrolling needs no layout:** it moves fragments under the container; the viewport moves over the page instead, so a
  full-page and a scrolled picture are the same drawing. Scroll anchoring: `engine/page/anchor.blood`.

## 5. Memory

**One owner per table, 32-bit ids for every reference.** `Doc` owns a `Vec` of 32-byte node records; attributes live in
a second column, 12 bytes each, with values in one text (`engine/dom/attrs.blood`). Freeing a page frees a few buffers;
nothing is traced. Ids can't go stale within a step, because slots are freed only after the change log drains; across
steps code holds a generation-checked `NodeRef`. A `Style` is eight interned group ids, so comparing styles compares
eight numbers.

JavaScript reads these columns in place: with each DOM answer the engine lends its columns, unchanged until the script
calls back or ends, so C++ answers `nextSibling`, `className`, `getAttribute` or `list[i]` alone.

Template contents and shadow roots are separate trees linked to their host. Plain walks never cross that link; lifetime
code (`free`, `has_wrapper`, `insert`'s cycle check, `group_root`) does.

**V8 decides what lives.** Each tree has one anchor object in V8; every wrapper points to it and it to all wrappers, so a
tree's wrappers, listeners and closures live and die together and V8 sees every cycle.

- Attaching or detaching moves wrappers to the other anchor (`Js.regroup`).
- Listeners hang on their wrapper (`Js.keep_on`), never on a root handle (`Js.keep`), which would keep a detached tree
  alive through its own listener.
- Non-node objects: V8 reports dead wrappers and Blood frees the rows (`Js.take_dead_objects`).
- A node moved into another page's document is packed and rebuilt there (`Page.pack`, `Page.unpack`), and its wrappers
  repointed (`Js.tree_moved`).
- A detached tree no script touched has no wrapper and is freed at once.

## 6. Crossing into C

**Never hold the page while JavaScript can run.** `node.click()` runs listeners that call the DOM again. So a binding
takes the page, works, puts it back, then runs what the work caused.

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

`nt.page` can't name `nt.script`, so it queues a `Task`. Get it wrong and `Handle.with` answers `None` rather than
corrupting memory.

| Topic | Decision |
|---|---|
| Bindings | One table of interfaces and members, one C++ callback, one Blood `match`; no C++ per method. Hot getters use V8 fast calls |
| Strings | UTF-8 in Blood; ASCII copies straight into V8. The DOM counts UTF-16, so bindings convert |
| Skia | One call per tile with the whole display list as bytes |
| Fonts and images | Owned by Skia and HarfBuzz; Blood holds ids |
| TLS and HTTP | libcurl, the system's on macOS and our own on Linux, never Blood's unaudited TLS. `nt.net` follows redirects and keeps cookies, since interception and the request log need every step |
| `crypto.subtle` | BoringSSL at the pinned Chromium's commit (`native/crypto`); keys cross as bytes |
| Memory | Whoever allocates frees; buffers are lent for one call |
| Unsafe code | `std.Unsafe`, C and C++ only in `native/*` |
| Assembly | None: five routines were measured on the M1 and none sped up a whole step. Try `std.simd` first |

### What depends on the machine?

The costly part of a port is the unwritten assumption, so everything that
depends on one machine sits behind a small interface with a portable version and a test that both agree:

| What depends on the machine | The interface | On macOS | On Linux | What must be equal |
|---|---|---|---|---|
| Assembly, once we have some | A C header in `native/` | arm64 | plain C | Every byte |
| SIMD | `std.simd`, up to 32 bytes wide | NEON, by the compiler | A loop over single values | Every byte |
| Raster | `nt.paint.Raster` | Skia on the CPU | The same. `Raster.Plain` only fills rectangles, for tests | Every pixel, also from a GPU that joins later |
| Video | `nt.capture.VideoEncoder` | VideoToolbox | `VideoEncoder.Plain`, which doesn't compress | Size, times and number of frames. Lossy pictures differ |
| Waiting | `native/poll/nt_poll.h` | kqueue | epoll | Which events come |
| HTTP and TLS | `nt.net.Fetcher` | libcurl, and `nt_http.c` for loopback | The same | What the page gets |
| Installed fonts | The font calls in `nt_sk.h` | CoreText | fontconfig and FreeType, both inside the program | Only the rules. The fonts are others |
| Sandbox, key store, folders | `native/guard` | Seatbelt, Keychain | seccomp with a process that opens files, and a key in a file | Nothing. It must say what is missing |

The machine is chosen at build time (`Link` in `package.blood`, `@target(os: ...)`, `std.os.target()`, `#if` in C), so
nothing is decided at run time. What pages see (user agent, default fonts) belongs in per-system tables, not conditions.
`native/deps/build.sh` turns off fused multiply-add for C++, since one bit can move a pixel. We rely on 64-bit addresses,
little-endian numbers and threads, not on page size, cache line size or unused address bits.

## 7. Correctness

Authority: the pinned Chromium, then the standard, then our taste.

1. **Port, don't invent.** Layout and paint follow the Blink files named in each package, with `LayoutUnit` arithmetic and
   the same rounding at the same points; layouts that round differently fail by a pixel.
2. **Compare structure before pixels:** styles, then boxes, then pixels. The first level that differs holds the bug.
3. **A tolerance is a debt** and names its reason in the harness.

## 8. Safety

Pages load third-party code, so treat them as hostile.

- The process is sandboxed, and passwords stay in a second process no page code reaches ([sign-ins](sign-ins.md)).
- Page-derived keys use `std.SecureMap`; nesting, counts and lengths are bounded; arithmetic on page data saturates (`Lu`)
  or wraps on purpose.
- A page can replace any function our JavaScript calls, so what it may not know never reaches JavaScript: cross-site
  answers stay in `engine/script/truths.blood`, and each operation checks whose number it was given.
- V8 has pointer compression and its own sandbox, but all contexts share one process: contexts that must not trust each
  other need separate browsers.
- Blood is pre-alpha with known ownership-checker gaps; CI pins one version, and parsers and the page handle are fuzzed.

## 9. How to think about changes here

1. **Same code as Chromium, or only the same answer?** Same code: wrap it. Same answer: port it.
2. **Who owns this data, and for how long?** If the answer has an "or", use an id.
3. **Can JavaScript run in the middle?** Then split the step in two.
4. **What happens on the second frame?** Agents mostly make small changes to a loaded page.
5. **What will an agent see when this is missing?** A ledger entry is fine; a silent wrong pixel is not.
6. **Is it only true on a Mac?** Then it goes behind an interface in `native/`, with a portable version.
