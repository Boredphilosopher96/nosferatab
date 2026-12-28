# Architecture

Why the engine is built this way, how its parts fit, and what each decision costs. Companions:
[agent surface](agent-surface.md), [sign-ins and the sandbox](sign-ins.md), [compiled scripts](compiled-scripts.md),
[warm starts](warm-starts.md) (a design only) and [performance](performance.md). Each package's contract file is named
below; the code wins where this text lags.

## 1. The problem

An agent changed some CSS and needs to know, in well under a second, whether the page looks right.

Chromium gives the right pixels but is built for a person at a screen: many processes, a compositor producing frames
nobody looks at, debug protocols made for a DevTools window. The agent waits, pays memory per page, and gets a picture
without an explanation. Lightpanda drops nearly all rendering: it lays out and draws text, but no backgrounds, borders,
images or page fonts. Fast, but what it draws isn't what a person sees.

So we need Chromium's *result* without Chromium's *machinery*. Everything below follows from that.

## 2. Engine strategy

### What must be the same code, and what only the same answer?

For each step of rendering a paragraph: can a rewrite from the description give the identical result?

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

The middle group is where Chromium spends memory and time for reasons we don't share, and where our design pays off.

### The options

| | A. Embed Chromium's renderer | B. Our engine, Chromium's libraries | C. B, plus Chromium as a safety net |
|---|---|---|---|
| Match on day one | Exact | Almost nothing renders | Almost nothing renders in ours, exact on request |
| Match on supported features | Exact | Boxes exact. Pixels exact where our Skia equals Chromium's | Same as B |
| Match on everything | Exact, always | Never complete. The long tail is years of work | Known gaps are reported, and Chromium can answer them |
| Memory and start-up | Chromium's own. We can trim, not change it | Ours to design | Ours, except when the net is used |
| Debug answers | What DevTools offers | Anything the engine knows | Anything the engine knows |
| Building it | Tens of gigabytes of source; Blink has no supported way to stand alone | Our size | Our size |

**We chose C.** A gives up the reason the project exists. B alone would sometimes be silently wrong, the worst property
a testing tool can have. C keeps B and makes its gaps visible:

- The **feature ledger** (`nt.base.Ledger`) records unsupported CSS, APIs and media as they are met. Every screenshot
  says `exact` or lists what may differ.
- `nosferatab compare --reference chromium` runs the page in an installed Chromium and names the elements whose computed
  styles differ and the boxes where the layouts first part. Optional, off by default.

### How close are we?

| What | State on 27 December 2026 |
|---|---|
| Harness fixtures | All boxes and computed styles are equal. On Linux 182 of 192 pictures are, and the harness shows what differs in the rest |
| Web platform tests | 94.5% of the counted files that the pinned Chromium passes over HTTP. `harness/wpt/expected.json` holds them |
| Whole apps | Grafana's and Superset's own Playwright suites run. Their failures are compared with Chromium's one by one |
| WebGL 1 and 2 | Equal to Chromium's software drawing in every pixel of the map and chart libraries we tried |
| Not there | WebRTC, `MediaRecorder`, Web Audio, MediaSource, decoded video, WebGPU. `window.print` does nothing. The ledger reports them |

Trust the checks CI holds over this table. Two risks:

- **Skia versions.** Skia is compiled from the reference Chromium's commit and settings (`native/deps/skia`), which decide
  the last bits of curves, blurs and blending. When the reference moves, `lock.txt` and `config.h` move with it.
- **Font selection.** Chromium asks CoreText, then applies its own rules. Our text layer must apply the same rules, not
  just call the same API.

### Why software raster?

A GPU is faster at pixels but not at *reading them back*, which is all we do. CPU raster repeats exactly, starts without
a GPU context and uses less memory. The reference Chromium runs the same Skia CPU code, so equality is a fair test. If
large pages prove slow, Metal can go behind the `Raster` service with the CPU beside it.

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

### What must two pages share?

**Goal: half of Lightpanda's memory, 17 MB for 10 pages and 68 MB for 50.** On the M1 Max a process that ran one script
takes 5.8 MB; another V8 isolate 1.7 to 2.0 MB; another context in an isolate about 0.3 MB (measured on Linux). So a page
can't have its own process, and most can't have their own isolate.

| Isolation | What a context has to itself | 10 contexts | 50 contexts | A crash in our code ends | A page stuck in a loop stalls |
|---|---|---|---|---|---|
| `process` | Process, thread, isolate | 83 MB | 415 MB | Itself | Nobody |
| `thread` | Thread, isolate | 27 MB | 113 MB | Itself | Nobody |
| **`shared`, the default** | Its page and its JavaScript globals | **16 MB** | **56 MB** | Itself | The other pages of its lane |
| *Lightpanda, measured* | *Process* | *35 MB* | *136 MB* | | |
| *Chromium, measured* | *Process, partly shared* | *432 MB* | *1,974 MB* | | |

Only `shared` is built; the other two were rejected. Our figures add measured parts: 0.3 MB for a page of 1,000 elements,
1.5 MB for fonts. V8's share of `shared`, measured on the M1 Max with compressed pointers and a collection after each
load: 5.2 MB for 1 context, 10.1 for 10, 32 for 50, leaving about 6 MB at 10 and 24 MB at 50 for the rest. The totals are
a promise only once `lanes` measures them.

A **lane** is one thread with one V8 isolate and up to 64 contexts. A context never leaves its lane, since V8 objects
can't move between isolates.

**Which lane a new context gets:** an idle one holding fewer than 64; else a new lane, up to one per performance core;
then the one with the fewest contexts. Ten agents that mostly think share one lane; ten opening pages at once get up to
eight on an M1 Max. Under load we trade memory for speed: a lane costs 2 to 4 MB. An empty lane ends after a second,
except the first. Because contexts can't move, pages opened one by one that then all load at once still take turns.

### What happens when a page opens a page?

`window.open`, a link with a `target` or a form makes a page in the same context, so the same lane,
`nt.driver.Browser` and isolate.

- **Numbering.** Drivers number their own pages and can't be asked mid-script, so each context has 16,384 numbers of its
  own above `0x8000_0000` (`own_pages` in `app/lane.blood`), and the front end hears of the new page through the event
  `Opened`. Agents count pages in the order they see them, so there it takes the next number.
- **When it runs.** At once for an agent. For a CDP client the page is `held` and loads nothing until `Release`, which
  the server sends once every session waiting for the debugger has let go, so routes and init scripts are in place.
- **What windows see of each other.** One shared table, `nt.script.Windows`: names, openers, origins, storage. Another
  page's window is an `OtherWindow`, which looks up each global in that page's context, or refuses across origins.
  Nobody holds the table while a script runs, and microtasks wait until no script of any page is on the stack.

A browser has at most 256 pages; then `window.open` answers `null` and the ledger says why.

### Where do downloads go?

An answer Chromium would save (`nt.net.Head.is_file`) becomes a stream once its headers arrive, whatever its size. It
leaves its page as a `Download` of the `Browser`, written piece by piece, and survives the page closing. Links with
`download` start such a request themselves.

**The page chooses the name, the driver the folder.** `nt.net.file_name` strips anything that could lead elsewhere, by
Chromium's rules, and the file has a random name until complete. Without `Browser.setDownloadBehavior` nothing is
written: the driver hears of the download and that it was canceled.

### Who waits for the drivers?

Ten lanes share one port. A thread in between would cost every command two thread switches, so `app/hub.blood` has
none: what lanes share (sockets, protocol state, which lane has which context) sits behind one lock, and a lane takes its
own commands and sends its own answers.

One thread at a time waits on the sockets by holding the `Door`. An idle lane takes it, so an agent sending one command
after another always finds its own lane at the door and nothing switches threads. A lane going to work leaves the door:

| Meanwhile | Who takes the door |
|---|---|
| The work takes less than 0.3 ms, as most does | The same lane, when it is back |
| Another lane has nothing to do | That lane, when it falls asleep |
| The work goes on | The **porter**, a thread without pages, when nobody has looked at the sockets for 0.3 ms |

So the browser answers and opens pages while every lane runs a long script, and ends within 0.3 s of being told. The
porter costs a stack. While commands flow it wakes on its own after each nap, since waking it would cost each command
two thread switches; with one lane it naps 2 ms, since nobody else could take a command sooner. `tools/lanes-test.mjs`
runs twelve agents at once, some crashing or closing their pages halfway, over a socket and over Playwright's pipes.

**`alert` in a lane.** It must stop the script mid-way with V8 and the context taken, so the lane waits right there
(`app/desk.blood`): it hands the hub everything the page told so far, dialog last, and sleeps without a lock. Another
thread at the door brings the answer. If a driver closes the page or leaves, the protocol state cancels the dialog, so
the lane wakes only one way besides the browser ending. What arrived for the lane meanwhile keeps its order. The wait
doesn't count toward the script's time limit.

While a dialog is open, **the lane's other contexts wait too**; new contexts go to other lanes. Chromium would go on.
Once every lane waits at a dialog, new contexts wait as well. A test that answers its dialogs doesn't notice; one that
opens a dialog in one context and then works in an older one can hang if they share a lane. `beforeunload` holds only
its page, since no script awaits that answer. Without a driver that enabled the `Page` domain, and over MCP, dialogs close
at once and the page log has their text.

Rejected: **one socket thread** (simpler, but each command waits for two wake-ups of 10 to 50 µs each, against about
200 µs for a whole evaluation) and **one lock around everything** (a page's work holds no lock, so ten pages take as long
as one while cores are free).

### What if one page misbehaves?

Sharing must not change a test's result:

| A page | What happens | Neighbors in the lane |
|---|---|---|
| Trips a failed check in our Blood code | The command answers `crashed` with the trap. The context is closed | Go on |
| Loops forever | In `mcp` a watchdog stops the script after 15 s of real time without a pause, or after `--script-limit`. Under Playwright and `serve` it runs on, as in Chromium, until its page is closed. The page goes on with its next task, and the agent reads which line it was | Wait. The wait does not count against their timeouts or their virtual time, and their replies report it as `stalled_ms` |
| Fills the JavaScript heap | V8 warns near the limit. We raise the limit once, stop the running script and close its context | Go on, unless the memory isn't given back. Then the lane ends |
| Opens a dialog | Its script waits for the driver, or not at all when none listens | Wait, as above |
| Stops at a breakpoint | Its lane waits, as Chromium's does | Wait, as above |
| Makes V8 or Skia crash, or overflows the native stack | The process ends, and with it every context | End too |

The last row is the real price of one process. V8 and Skia are the most tested code here, but for hostile pages or a run
nothing may end, use `process`: a small front door starts a child per context. `thread` gives the steadiest timing, since
no neighbor's script or collection delays a page. One context can ask for its own lane (`exclusive`), right for
measuring a page's performance.

**How a trap ends only one context.** In a program, a failed check ends the process; in a *library*, Blood catches it at
the exported function, which returns zero to C. Tested on Linux and the M1 Max: 200 of 200 traps caught, including inside
the thread pool and under a C callback, while other threads kept working. So `tools/build.sh` links a small C `main` with
Blood built as a library, and every turn of a context is an exported function (`program/calls.blood`). `chrome://crash`
trips a check on purpose; `tools/crash-test.mjs` uses it. A program from `blood build` ends at the first trap.

- Under V8, a trap in `host_call` returns to the C++ callback, which terminates the script; no C++ frame is skipped.
- `defer` doesn't run, so the interrupted call's memory leaks. The page lives in a `std.hot` slot, marked broken and never
  reopened. A process that leaked 64 MB takes no new contexts and is replaced when its last one closes.
- Entering costs about 6 ns.

**V8 and system fonts start late.** A lane starts V8 only when a page has script or an agent evaluates some, and builds
each interface when a script first names it, so a static page never pays. A world (V8's context) is only noted when it
opens; `make_ready` sets it up before its first script. The first system font costs 5.8 ms, so the text layer requests it
on its own thread while the page loads, only if used. Nothing lists all font families, which costs 18 ms on a Mac with
2,800 faces.

**Latency of a new page.** The front door accepts connections before anything else starts; V8 starts on the first lane
right after. An idle lane keeps one finished blank page, globals included, and collects V8's garbage then, when nobody
waits; V8's reserve of empty pages goes back to the system at the same moment. While a page opens, V8 defers full-heap
collections, since what a first render makes mostly stays. One command can carry a list of commands and answer once: a
CDP client spends more on its eleven round trips than the engine on a small page. Style sheets and scripts loaded by
several contexts are parsed and compiled once: the parsed sheet shared by all lanes, the compiled script by its lane.

**Who compiles a page's scripts.** Bundlers split an app into ten or more files, the largest taking 50 ms each, and a lane
compiling them in turn reads no answers meanwhile. So other threads compile files of 16 kB or more as they arrive,
longest first, while the lane does other work. A page of 12 files with 4 MB loads 60 ms faster on 4 cores. The lane never
waits inside a script: what isn't started or is still under way when a script needs it, the lane compiles itself. A
compiling thread may wait for a garbage collection, which only the lane can do. Unclaimed work is dropped when a page
closes, and beyond 32 MB of source. Nothing already compiled by the lane, or with bytecode, is compiled ahead.

### Threads

| Thread | Owns | Talks by |
|---|---|---|
| Porter | The sockets while lanes work | The hub, behind a lock |
| Lane, up to 64 contexts | Their pages, V8, style, layout, building display lists | Calls |
| Compiler, up to 6 for the process, only while there is something to compile | One script each, until it is done | A queue behind a lock (`nt_v8_ahead.cc`) |
| Raster, one per performance core, shared by all lanes | One strip of pixels. Each reads the finished display list, draws a strip and hands it to a sink | `PoolTasks`, disjoint slices |
| Network, one per lane that uses it | Nothing. It goes on with requests (`native/tls`) when the lane hasn't looked at its answers for 4 ms, as while a script runs. Otherwise the lane does that itself | A lock, and a queue of `nt.net.Event`, bounded so that a fast download waits for the page |

**The lane reads answers itself** because an answer taken by another thread costs two thread switches, 10 to 50 µs each,
and a shop page has seven. The lane sleeps on `nt.poll`, a thin layer over epoll and kqueue, where request sockets are
their own set, so the lane wakes when one has data and reads it on its next turn.

**Not libcurl for everything.** Most pages under test come from the same machine without TLS. For those,
`native/tls/nt_http.c` speaks plain HTTP/1.1, saving about 130,000 instructions per request that libcurl spends on
features they don't need and repeated polling. libcurl handles the rest: other machines, TLS, WebSocket, proxies, and
requests whose headers change how they are sent. A page needing none of it never loads libcurl. Both send the same
request and emit the same events.

**Decompression** is ours for both paths (`native/tls/nt_unpack.cc`): gzip and deflate with the system's zlib, Brotli and
Zstandard with the pinned Chromium's decoders, built by `native/deps/build.sh`. When libcurl decompressed, macOS's build
lacked the newer two, so servers sent us more bytes than Chromium and files came under another name in `Vary`-keyed
caches. As in Chromium, only https and the same machine are offered them.

**Backpressure.** Pieces that arrive faster than the page reads wait in a queue; past a limit the socket waits. libcurl
can keep the piece it is handing over (`CURL_WRITEFUNC_PAUSE`) but loses it, reporting success, if the server closes
meanwhile. So we always take the piece and pause the socket after libcurl's turn. A page with 8 MB its scripts haven't
heard of yet doesn't fetch more.

### Scripts without an end

JavaScript can't be interrupted from its own thread, so a watchdog thread (`nt_v8_watch.cc`) watches all isolates.
Entering and leaving V8 increments a counter, odd inside and even outside. If the watchdog sees the same odd value past
the limit, it interrupts that isolate, which notes script, line and function before unwinding. Cost: two plain writes per
script; the thread sleeps while nothing runs. Time at a breakpoint or waiting on the network doesn't count.

Page time then advances by the limit; otherwise a timer that hangs every 10 ms could hold a 5 s command for hours.

**Loops waiting for time.** With virtual time, `while (performance.now() < end);` would never end, since time stands
still within a task. After 4,000 reads in one task, each further read advances page time by 0.1 ms. That counts reads,
not real time, so every run repeats. `Date` and `performance` follow this one clock (V8 asks its platform, the shim asks
the page). The price: an unused page's `Date` falls behind the wall clock until it reloads.

### Workers

A worker must not hold up its page, yet a test needs both on the same clock, and "the page has settled" must include its
workers.

So a worker shares no objects with its page. It has its own global scope, event loop, timers and requests
(`nt.script.Host`, with an empty page that only knows its address), starts with copies of what it needs (address, name,
viewport, key), and then exchanges letters holding no JavaScript handle, object number or node:

```mermaid
flowchart LR
    subgraph P[Page]
        PW[Worker object] ~~~ PI[Inbox]
    end
    subgraph C[Channel, behind a lock]
        Q1[Queue to the worker]
        Q2[Queue to the page]
    end
    subgraph W[Worker]
        WS[Global scope] ~~~ WI[Inbox]
    end
    PW -- "message: bytes and moved buffers" --> Q1 -- letter --> WI
    WS -- message --> Q2 -- letter --> PI
```

- A message is V8's serializer output plus moved buffers; it belongs to no isolate.
- V8 can't clone a `Blob` or `File`. When it stops at one, the message is rewritten with a stand-in for each and their
  bytes go along as a second clone. Messages without blobs pay nothing.
- A channel has two ends, each with a queue and the inbox of whoever holds it. `MessagePort` and `Worker` are both ends.
  Moving a port changes only the inbox; its queue stays, so nothing is lost in transit.
- Errors, a worker's end and ledger gaps are letters too.
- The clock is the page's. With virtual time it jumps only when page and all workers wait.

**Where a worker runs** depends on the clock. Virtual time must repeat exactly, so page and worker take turns in a fixed
order. In real time, as under Playwright, a worker gets a thread:

| | Virtual time: in the page's lane | Real time: a thread of its own |
|---|---|---|
| Thread and V8 isolate | The page's | Its own |
| Memory for each worker | One V8 context, 0.5 MB | 3 MB, for pages with workers only |
| Until its first message | 3 ms | 5 ms |
| A worker that computes for a second | The page waits, and a test can't see its spinner turn | The page goes on, as in Chromium |
| Turns | One task, then the other side's | Both at once |
| `terminate()` on a loop without end | Can't be called, since the page waits. The watchdog stops the worker's script | V8 is told to stop it |
| `SharedArrayBuffer` | For pages that are cross-origin isolated | The same |
| `Atomics.wait` | Throws, because the page would wait too | Sleeps, as in Chromium |

The page's lane leaves a `Seed`, from which `app/crew.blood` starts a thread. Besides letters, both sides share one small
`Remote`: whether the worker has work (so "settled" covers it) and whether the page wants it to end.

- **Network:** the page's. A worker sends the page's cookies and a driver sees its requests among the page's. The
  context's session sits behind a lock both threads take for microseconds, never while waiting; whoever finds an answer
  for the other thread wakes it.
- **Databases:** the page's too. A worker is one more tab of the context's store, behind a lock; the store records which
  threads wait for a database, and whoever frees it wakes them.
- **Ending a worker whose script doesn't end:** the page's lane tells V8 to stop it from outside. A lane waits for its
  workers before closing the connections they use. `tools/workers-test.mjs` closes pages while their workers compute,
  load and start.
- Workers made by a worker share its thread.
- **Who hears a worker.** Uncaught errors always reach the page, for `logs`. Console output costs something only once
  someone listens: the page then tells its workers (`engine/script/ears.blood`), and each, however deep, sends lines
  straight to the page's inbox. A CDP client attaching to workers gets a target and a V8 inspector session for each, as
  in Chromium. Protocol messages are letters too, and a worker can be held before its first script until the client has
  set up its session.

### Service workers

A service worker answers for all pages of its origin and outlives any of them, so it can't hang on a page. Each browser
context has a *fleet* (`engine/script/fleet.blood`): registrations, script versions and states, the pages and workers
each controls, and pending errands (register, update, unregister).

It runs in the pages' lane and isolate, as its own host. The fleet has no loop: whichever page gets a turn gives one to
the fleet, which advances one step, an errand or one task of one service worker. So:

- "The page has settled" includes service workers' work, and a test can wait for it.
- Time passes for a service worker while any page runs and stands still when none does.
- One that computes for a second holds up its pages; in Chromium it has its own process. Moving workers to their own
  lanes, as above, will end that here too.

**Lifetime:** until the last page of its origin closes. The fleet keeps the script's text and imports, so the next event
restarts it with fresh globals; Chromium stops idle ones after 30 s, so scripts already cope. Registrations end with the
browser context. A profile keeps caches but no registrations: a page registers its worker again on the next visit.

**Cost per request:** nothing without a service worker (the session checks two lists are empty). With one:

```mermaid
flowchart LR
    P[Page] -- request --> S{Session: is the page controlled, or the address in a scope?}
    S -- no --> N[Network]
    S -- "yes: held back" --> F[Fleet] -- "news: fetch" --> W[Service worker]
    W -- "respondWith: head, then pieces" --> S2[Session] -- answer --> P
    W -- "no answer of its own" --> N
```

The session (`engine/net/handed.blood`) keeps the request throughout: it checks whether the page may have what the worker
answers, follows redirects, and logs for the driver as for any answer. So a page, font or image can't tell the
difference, and streams arrive as made. What the worker fetches itself is its own and never comes back to it.

Pages see a JavaScript mirror (`service.blood`). Each change and each answer is a letter, so attributes, events and
promises change in the order things happened.

### Shared workers and channels

A `SharedWorker` serves every page of an origin that names it; a `BroadcastChannel` reaches pages and workers alike. Each
needs one place to look, and different threads look:

| | `SharedWorker` | `BroadcastChannel` |
|---|---|---|
| Who looks | Only pages, which are all on the lane of their browser context | Pages and workers, on any thread |
| Where | A `Run` in the lane's `Hosts` (`engine/script/shared.blood`) | The `Air`, behind a lock (`engine/script/broadcast.blood`) |
| By what | Context and origin, address, name | Context and origin, name |
| What goes there | A connection: a message with a port | The message, copied for each listener as bytes |

An origin without a name, such as a `data:` worker's, gets a place nobody else finds.

**A shared worker belongs to all its pages** and ends with the last. It is the same kind of host as a dedicated worker,
on its own thread or, with virtual time, in the lane, where any of its pages gives it turns (others may be asleep) and its
clock only moves forward. Its letters go to a desk no page owns; whichever page has the next turn passes them on: a load
failure to all pages; errors, console and gaps to the first page, for agents, with the next taking over when it closes.
CDP clients see a `shared_worker` target under the browser session. Since that first page announces it, it becomes a new
target when the page closes; Chromium keeps the old one.

**No message is lost while a page closes:** a sender hands out all copies while holding the `Air`, and a host leaves the
`Air` before closing, so what arrives is read or freed. A page using neither pays for three more names on its window,
which V8 makes when a script asks.

### Frames: pictures, video and live view

A full RGBA frame is 3.7 MB at 1280x720, and a recorder would copy it at least twice. So there is no full frame. Raster
threads draw a strip into a small buffer and lend it to a **sink**, called from several threads at once with disjoint
strips whose `y` and height are multiples of 16. For video a strip is cut into 256x64 px cells, handed one at a time.

| Sink | What it does with a strip | What it keeps |
|---|---|---|
| PNG | Compresses it as its own block | Compressed strips, with a hash of each, until the browser rests |
| Video | Converts its cells to NV12 in the recording's own copy | That copy and two or three pixel buffers, 1.4 MB each, only while recording |
| JPEG, for CDP's screencast, which Playwright records from | Compresses the runs of about 128x16 px whose pixels changed, each with its own restart marker | Compressed strips, with a hash of each run |
| Compare | Compares it with the same rows of the baseline | The differences |

- **Sticky and fixed boxes, and what a box scrolls, get their own tiles,** as Chromium draws them apart from the page, and
  so does what lies over them. `engine/paint/sheets.blood` deals the list out like its compositor, with `nt.layout` saying
  when a box sticks (`Tree.sticking`). Raster starts new tiles at each `Sheet`'s corner. A box with a running, paused or
  filling animation of transform, opacity or filter is its own plane, and an image in a sticky, fixed or scrolled box
  counts from that box's corner (`List.corner`).
- **Screenshots redraw and recompress only changed parts** since the tab's last one. A part is 32 rows of a row of
  Chromium's tiles, with the same pixels whether or not the rest is drawn. Its hash also covers what other parts affect
  it: where sheets begin, everything in an enclosing layer, and where each sheet's tiles start, which `List.settle` works
  out once. A page with filters has one hash.
- **Unchanged cells are found before drawing** (`engine/paint/strips.blood`). Each cell hashes the operations touching it;
  equal hashes mean the sink reuses what it has, and all equal means no new frame. For JPEG a cell is a whole strip.
- **A cell's pixels depend only on page state,** not on history, so recordings compare by pixels. Skia smooths curves
  slightly differently near its canvas edge, so each cell is drawn on its own canvas from just the operations in its
  hash. Strips a `backdrop-filter` reads are drawn and compared whole.
- The encoder gets a copy of changed strips; its own thread builds the next picture from them and the previous picture,
  which VideoToolbox may still be reading.
- The driver asks for a frame after a turn that changed the page, at most `fps` times per second of page time, and once
  for the final state. Frames carry page time, so a resting page costs nothing and virtual-time video plays at the right
  speed.
- Encoding is asynchronous. Changed strips wait packed (a block equal to the row above is only marked). Up to 3 MB may
  wait, or 12 MB while the encoder starts (0.1 to 0.3 s); beyond that the next frame is skipped and counted, and the page
  never waits.
- A command's result is drawn after its answer goes out, so an agent pausing between commands doesn't wait for recording.
  A command that takes page time gets one frame at its end, plus one for what was on screen long enough before.
- In virtual time no frame is skipped: page time stands still until there is room.
- A contact sheet is built from the video's frames while recording, averaging only changed strips. Up to nine small
  pictures, about 1.2 MB.
- A recording notes a hash of each changed 64x64 px cell in MP4 `uuid` boxes players skip: 5 bytes a cell, 1.2 KB when all
  of 1280x720 changed, 0.1 ms. Two recordings are compared by these notes without decoding, aligned by content rather
  than time (`agent/capture/reel_compare.blood`). Only the picture of a difference decodes one frame of each, via the
  `VideoEncoder` service.
- Screencasts are drawn at their own scale from the display list.

### What moves without a script?

A browser with a screen polls 60 times a second for motion. Here page time is the only input. `Page.set_time(ms)` moves
the document timeline; `nt.style` computes from time alone where each transition and animation is, and marks only
elements whose moment differs from what they show. The next update styles those. Same times give the same pictures in
any steps, and a resting page costs nothing.

The event loop runs a frame when a script asked for one, when a style changed on a page with moving styles, and when a
transition or animation begins, ends or restarts with a listener. Not for a spinner nobody watches. A recording asks for
every frame that looks different (`watch_frames`). In a frame: timeline first, then events, then
`requestAnimationFrame` callbacks, then styles. What starts there has time 0 there. `show` does the same between frames,
without callbacks, after each agent command.

**Navigation** has one history for a page and its frames (`joint_history.blood`): a list of steps, each with the entry
every frame shows. Every way to leave a document (link, form, `location`, `history`, meta refresh, agent) first asks the
documents concerned, outermost first, through the Navigation API. Its rules are JavaScript compiled when a page first
touches `navigation` (`navigation_js.blood`) and driven step by step from `navigation_api.blood`, so no page or realm is
held while handlers run. A page that never uses it pays nothing. When the first document arrives in a new same-origin
frame or window, the window scripts already hold stays, with what they set on it (`nt_v8_bequeath`).

**Frame order** follows Chromium. A frame is due at the first beat since the last frame that the requesting task had not
passed when it began. It waits for jobs queued before that and precedes later ones: timers whose time came during a long
task, and messages to ports that the task sent. After 100 ms without a frame it precedes everything. `order` in
`engine/script/loop_tests.blood` shows it case by case.

**Moving values are one more cascade step.** `compute` makes the style without them, which the cache shares, then layers
them on: below `!important` for animations, above everything for transitions. Both keep needing the element's style
*without* them, hence two steps. Every frame leaves an unneeded style behind; `Styles.sweep` collects them once 2048 pile
up, so a long recording takes no more memory than a short one.

#### How does an animation follow scrolling?

Scroll position is known only after layout, but animations change layout. So each frame snapshots after layout
(`Page.follow_lines`, `engine/page/timelines.blood`): for each timeline, its position and which px of scrolling are its
start and end (`nt.style.Seen`). Until the next snapshot, animations and scripts see only that. If a snapshot moves
boxes, the frame looks again, at most three times. An element's path through its scroll container, with what sticks
around it, is `Tree.passage` in `nt.layout`.

In `nt.style` such an animation has a `Line` whose times are px of scrolling, not ms, so the timing model is unchanged and
scripts see percentages. Keyframes like `entry 10%` have no place until a snapshot, then get their own key set
(`settle_keys`). Script-made timelines live in `Page.lines`. A page without any of this pays one comparison per frame.

### How does a page change its state with a view transition?

The old state must stay on screen after its elements are gone. On capture, each participating element is painted alone
into a display list, then a picture (`Raster.keep_picture`), at window scale. The new state needs no picture: it is a
plane (`PLANE_CAPTURED`) painted live where its pseudo-element is. The `::view-transition` tree is ordinary
pseudo-elements (`Pseudo.View`) with styles `nt.page` writes, so animating it is the existing cascade and animations.

`engine/page/view.blood` knows who takes part and where; `engine/script/view_ops.blood` the promises and timing. While the
transition callback runs the document has no frames, and screenshots and recordings show the old state, as in Chromium.
A cross-document transition hands `Carried` from the old page to the new. A single-element transition
(`BoxGroup.scope`) puts its tree under that element and holds nothing else.

### What happens when a script writes style sheets?

`insertRule` parses only the new rule into the sheet's tables. Text appended to a `<style>` is read when someone asks for
a style or the sheet, so 300 appends cost one read.

A list of sheets is filed once into one index (`Rules`, `engine/style/rules.blood`). Finding an element's rules looks
there, at a cost independent of the number of sheets. A new rule is added to the index; only a change to what others mean,
such as layer order, refiles them. Another tree with the same sheets reuses the index.

Custom properties are layered: a row holds what an element changes, over a table shared with its parent. When a root
variable changes, elements whose own rules are unchanged recompute only if their style used it, without selector matching.

Many elements are alike: when many are styled at once, one of each kind (`kinds.blood`) is matched, and the rest only
against selectors about position and state.

Style and layout are single-threaded: JavaScript forces them synchronous anyway, test pages are small, and incremental
work beats parallel work. If a profile shows a large first layout dominating, split it by independent subtrees.

### What if a picture takes too long to draw?

Each tile draws everything its pixels depend on, even from outside it. One wide blur multiplies that a few times, and a
page can nest hundreds. So before its tiles, a picture totals what all tiles' filters would draw (`Raster.open_drawing`).
Up to about 3 s of work nothing changes and the pixels are Chromium's. Beyond that, bands of 1024 rows are drawn once and
tiles copy from them; if still too much, blurs reach less far. The time limit, 30 s or `--timeout`, is checked between
operations, and a late picture fails with `timeout`. A single operation's cost must be bounded where it is drawn, since
nothing can stop Skia mid-operation.

## 4. Packages

A package may use only those with a smaller order; `blood check` refuses the rest, since manifests list dependencies.

| Order | Package | Contract | Job |
|---|---|---|---|
| 1 | `nt.base` | `engine/base/*.blood` | Ids, `Lu` lengths, atoms, feature ledger |
| 1 | `nt.coding` | `engine/coding/legacy.blood` | Text in the encodings older than UTF-8, both ways. The tables come from `tools/gen-encodings.mjs` |
| 2 | `nt.dom` | `engine/dom/doc.blood` | Document tree and its change log |
| 2 | `nt.text` | `engine/text/shaper.blood` | Font matching, shaping cache, line breaks |
| 2 | `nt.image` | `engine/image/images.blood` | Image headers, `srcset`, and which image an element shows |
| 2 | `nt.net` | `engine/net/types.blood`, `engine/net/session.blood` | URLs, cookies, redirects, cross-origin rules, WebSocket, interception, request log, `blob:` addresses. One `Session` per browser context; its pages share it through a `SessionRef`, and each takes only the news for its own number. A session can hold several contexts, each with its own cookies and HTTP cache, for drivers that open many. The cache is in memory, keyed by site and address, holds 32 MB and goes with its context. It asks about answers without a lifetime each time, where Chromium guesses one, so an edited file never looks old. The contexts of a browser also share a list of the files that documents needed, only their addresses, to ask for them sooner (`engine/net/ahead.blood`). Passwords for Basic and Digest come from the address, from `Session.set_login`, or from what the server has taken before. The log and the notes never show them |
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
| 11 | `nosferatab` | `app/run.blood` | Front door, lanes, command line |
| 12 | `nosferatab.program` | `program/main.blood` | The executable: real layers, and what V8 and the lanes call through C |
| 12 | `nosferatab.tests` | `tests/host_tests.blood` | Tests of the whole browser with stand-ins |

`nt.cdp` and `nt.mcp` only translate: bytes in, commands out, replies in, bytes out. They can't name `nt.driver`; `app`
connects them. `Browser.submit` never waits and `Browser.turn` does one piece of work, so a loading page holds up no
other. A command queues behind the tasks its page has ready when it arrives (`nt.script.line_up`), and input before them,
as in Chromium. Tests rely on this unknowingly: successive questions see a busy page some tasks later each time.

`native/*` implements the services `Js`, `Raster`, `Shaper` and `Fetcher`, and only `app` and `program` connect them. So
every engine package builds and tests on Linux with pure-Blood layers, such as `Shaper.Boxes`, whose characters are all
squares, so expected layouts can be worked out by hand.

The calls between stages, in the order a page makes them:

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

Each arrow is a function from one immutable input to one output, plus a cache. The change log makes the second frame
cheap: a changed class gives a set of elements whose style may differ, their new styles give a `Damage`, and the damage
says which arrows run again.

### Images

**What stays in memory:** the file, once for all pages showing it. Pixels are decoded while drawing, at about the drawn
size, and up to 32 MB stay for the next picture. After two seconds undrawn they go, along with what malloc still holds
from drawing. Each lane checks once, two seconds after its last work, when it also collects a heavy page's garbage
(`app/rest.blood`), so nothing keeps an idle process awake. Pictures within two seconds of each other, or a recording,
decode pixels that fit the 32 MB once. The price is the first picture after a pause: on a 4-core Linux machine 118 ms
instead of 10 for a page with eight photos, while the process shrinks from 31 to 17 MB. Pages without photos are
unaffected.

A page releases image files it no longer shows when it holds 64 images or 8 MB of them, and again whenever either
doubles. At rest it keeps at most 8 MB unshown.

**Animated GIF, WebP and PNG** frames follow from page time alone: when the image first showed, frame durations, loop
count (`engine/image/moving.blood`). A look computes one frame; between looks nothing happens. Only a recording or live
view asks when the next frame is due, and only for images in the display list.

- A shown frame has its own image id, so anything comparing display lists, such as reuse of unchanged screenshot parts,
  sees the change without a special rule.
- Most frames encode only what differs from an earlier one. A new frame is drawn over the last one's pixels if present,
  else over all frames leading to it; then the last one's pixels go, so one frame per film stays.
- Chromium starts an image at the frame where it first comes into view. Nobody looks at that moment here, so we take the
  later of when its file arrived and the last look at which it was absent.
- `drawImage` and WebGL take the first frame, as in Chromium. Images inside SVG files stay on it too; Chromium's don't.

### Canvas

Drawing at once costs a Skia call per script line, and a chart makes thousands between two pictures; keeping every call
until someone looks costs unbounded memory. So a context records its calls as a list, as Blink does, and Skia replays it
onto the canvas bitmap when the pixels are needed: a page picture, `getImageData`, `drawImage` from that canvas, or a list
past 8 MB.

```mermaid
flowchart LR
  js["fillRect, arc, fillText"] -->|nt.script| rec["List in nt.canvas"]
  rec -->|"draw_canvas"| bmp[Bitmap in Skia]
  bmp -->|"as an image"| list[Display list]
  bmp --> read["getImageData, toDataURL"]
```

- The bitmap keeps its state between lists, so `clip` and `save` span lists.
- A bitmap gets a new image id on every change, so a display list showing it differs by itself and the video cells
  compared by hash are redrawn.
- Bitmaps use the Skia archive's native order, R G B A on macOS and B G R A on Linux. Skia's older drawing code takes only
  that order and rounds differently from its raster pipeline, and Chromium's canvases use the older code.
- A large canvas's pixels wait until someone looks, while its list is short and names no other pixels or fonts (`can_wait`
  in `nt_sk_canvas.cc`). Pages make patterns on canvases they only turn into files, tldraw 680 MB of them for a moment;
  such a file is encoded from pixels that then go away.
- V8 hears after each task how much bitmaps weigh (`tell_weight`). Left alone it would collect only after some hundred MB,
  so `nt_v8_weigh` requests a collection once 32 MB, or as much as the heap holds, arrived since the last; what that frees
  is closed after the task.
- `Page.draw_canvases` runs before `Page.update` for every picture. Nothing may draw on a canvas while a display list is
  replayed.
- **Why `lineTo` doesn't cross into Blood:** the crossing costs more than the line. A member whose `args` start with `~`
  in `canvas_table.blood` returns nothing and can't fail in Blood, so `nt_v8.cc` checks its arguments and queues the call.
  Queued calls cross together as one host call (`WAITING_CALLS`), before any other host call and when a script returns,
  so order is as written and every read sees what came before. V8 may call such members straight from compiled code. A
  `lineTo` is one 32-byte record (`Waited` in `host.blood`).
- **A shaped word keeps its ink:** `measureText` returns the glyphs' bounding box, and finding the Skia font for it was a
  quarter of the call. The box follows from font and text, the word's key in `nt.text`'s cache, so it is stored there and
  goes with the word.
- Charts reset their font before every label, so `Styles.read_font` parses the usual form, such as
  `bold 12px "Helvetica Neue", sans-serif`, in one pass and leaves the rest to the CSS parser.
- The JavaScript half, such as `ImageData`, is `Interface.setup` in `canvas_table.blood`, run when a script first meets the
  interface; running it per page added 0.6 ms to each.
- An `OffscreenCanvas` is an `Objects` row owning a canvas element no script sees, so both kinds share all code; after
  `transferControlToOffscreen` it owns the page's element. Its clips have hard edges (`Context.hard_clips`), as in Blink.
- An `ImageBitmap` owns a bitmap number. Bitmaps are Skia's and belong to no thread, so a message to a worker carries the
  number. V8 is told the bytes hanging on wrappers (`Js.weigh`), or a script dropping big bitmaps would never trigger a
  collection.

**A worker's drawing on the page.** The worker draws on a hidden canvas of its own empty page. After each drawing task,
`show_drawings` copies the bitmap (sharing memory until the next drawing) into the page's `Inbox`. Letters queue there,
pictures don't: a new one replaces one the page hasn't taken, and pictures no longer shown go back for the worker to free.
A worker drawing faster than the page looks costs three bitmaps, not hundreds.

`filter` takes CSS filter functions. Page painting draws those as the compositor does, but Blink draws them in a canvas
through its SVG effects, which round differently. So both read the same parsed value, and `nt.paint.canvas_filter` writes
its own words for the canvas.

Missing, and in the ledger when used: `url()` in `filter`, WebP output, and font properties other than spacing and
`fontVariantCaps`.

### WebGL

Without a GPU we use the two layers Chromium uses when it has none: ANGLE turns OpenGL into Vulkan and validates calls as
WebGL requires; SwiftShader is a Vulkan driver compiling shaders for the CPU. Both come from the pinned Chromium's commits
and settings (`native/deps/gl`), since they decide each pixel, as Skia does elsewhere.

They take 11 MB on Linux and more on a Mac, and most pages never use them, so nothing of them runs before the first
context, not even constructors; a page without WebGL pays only disk. They are linked into the program: macOS trusts the
program's signature with the Keychain and couldn't vouch for a library beside it.

```mermaid
flowchart LR
  subgraph page thread
    js["webgl_js.blood, webgl2_js.blood: check arguments, keep what scripts can ask back"] --> buf["Buffer of words"]
    show["Page.show_canvas"]
  end
  subgraph WebGL's thread
    run["nt_sk_gl.cc: checks every word"] --> angle[ANGLE] --> swift[SwiftShader]
  end
  buf -->|"full, a question, or the end of a task"| run
  swift -->|"picture, once per frame"| show --> list["Display list, as an image"]
```

- **A buffer,** because a map makes many hundred calls per frame and most return nothing. A call that answers, such as
  `readPixels`, flushes and waits; everything else proceeds while the other thread draws. What JavaScript already knows,
  such as the bound texture, it answers alone.
- **Words, no pointers.** Words are the only way in; names, sizes and ranges are checked behind them, so the reading side
  could move to its own process without changing the JavaScript side, as Chromium's command buffer works. Today it runs in
  the page process, inside the sandbox, so a flaw in ANGLE or SwiftShader is a flaw of that process. `--no-webgl` closes
  this path for untrusted pages.
- **One interface for both versions:** `WebGL2RenderingContext` has all of version 1's calls with a few more rules.
  `tools/gen-webgl.py` writes the pass-through calls for both sides from Khronos' interface files.
- **Limits.** 16 contexts per page, then the oldest is lost, as in Chromium. 2 GB for all contexts, counted by ANGLE and
  SwiftShader (`native/deps/gl/rest.cc`); 256 MB of queued calls; 4 MB per shader. Draws only queue work, so the thread
  waits for it now and then (`Context::pause`), sooner when slow, and a list not done after 50 s costs only its context.
  A call taking 30 s, or a list taking 60 s, ends WebGL for the process, since compiled shader code can't be stopped
  midway; it can't be less, since a pixel-reading call waits for all shaders before it. Machine code isn't counted: about
  2.7 MB for a 400-line shader, and the last 1,000 or so are kept. SwiftShader keeps every shader's source until its device
  ends, so when the last context closes with over 24 MB kept, the device ends too; a new one takes about 5 ms.
- **Systems without a build:** `native/deps/lock.txt` names one per system, built and compared with Chromium by the `gl`
  workflow. Elsewhere `native/deps/gl/none.cc` stands in and pages get no context.

### Documents that arrive slowly

A server that streams a page in steps gets its scripts run as soon as they arrive, as in Chromium. A navigation asks for
its answer in pieces (`Ask.stream`), and the session hands them over once sure they are HTML and no driver may replace
them.

- `nt.page.arrived` sorts what has come. When all of it is there, the usual case, nothing differs from a whole document.
- Otherwise the page begins with the parser left open (`Page.expect_rest`) and pulls the rest from the network between
  tasks, so timers and frames run in the gaps.
- A script writing in such a gap starts a new document; one calling `stop()` ends the old one.
- If the connection breaks, the document stays "loading" forever (`Progress.Cut`), as in Chromium.

### Markup from scripts

`setHTML` must drop scripts and handlers, `setHTMLUnsafe` must not, and a stream gets its markup in pieces. All three are
one parser with a `nt.html.Treatment`: which sanitizer applies, if any, and whether scripts may run.

- The sanitizer works while the tree is built, or on the finished fragment, never on text, so dropped content is never in
  the page: no picture loads, no custom element upgrades.
- `Page.open_stream` keeps a parser between writes. Each step returns a `StreamStep`, because a script in the markup runs
  between steps, when nobody holds the page.
- The JavaScript half is a part a page gets on first use (`engine/script/parts.blood`).
- **Trusted types** are required by `Page.requires_trust`, from the header or a `<meta>`. Member letters `m` and `M` in the
  tables mean what `S` and `E` do and also pass the object, so Blood can tell a `TrustedHTML` from an equal string.
  `Js.code` tells V8 what a `TrustedScript` holds.

### Device pixels

At a device pixel ratio of 2, style could multiply every length by 2 so boxes snap to device pixels (a 0.5 px border is one
pixel wide), or layout could stay in CSS px with only the raster scaled (boxes snap to whole CSS px, the border is two
pixels). Chromium does the first in a window on a real 2x display, and the second under
`Emulation.setDeviceMetricsOverride`, which Playwright and Puppeteer use for `deviceScaleFactor`. Our references are made
the second way.

So every length from style to display list is in CSS px, and `raster_page` takes the ratio as its scale. Otherwise the
ratio matters only to media queries, `devicePixelRatio` and `srcset` choice; a ratio change alone needs no layout. We don't
match Chromium started with `--force-device-scale-factor` or on a real 2x display, where fractional sizes snap differently.

### Layout details

**Out-of-flow boxes come last.** An absolutely positioned box moves nothing in flow but needs its containing block's final
size. Flow layout leaves a placeholder at its static position (`Work.put_positioned`), and one walk afterwards sizes and
places each (`engine/layout/positioned.blood`). Its fragment is a child of its containing block, after the other children.
`Fragment.order` keeps the document order painting needs, with `Tree.ranks` where an anonymous block changed it.

**CSS anchors are found on the same walk** (`engine/layout/anchored.blood`; `engine/page/anchor.blood` is scroll anchoring,
something else). By the time a box is placed, the walk has passed everything Blink lets it anchor to, so it notes where
anchors are and which scroll containers, sticky boxes and transforms surround them. An anchored box's style holds its
anchor functions unevaluated, plus one style per `position-try-fallbacks`; layout evaluates them and tries the styles in
turn. The box goes where its anchor shows now, so scrolling an anchor needs a layout (`Tree.follows_anchors`) that relays
out only anchored boxes. Blink instead translates the box and lays it out later. A page without `position-anchor`,
`position-area` or an anchor function skips all of it after one check of `Styles.anchor_use`.

**Tables.** A table's fragment covers its captions too. With captions, columns or collapsed borders, `Fragment.text`
points into `Tree.tables`: where the grid is, which columns have a background and where, and one entry per grid edge with
the style whose border won. That is why a cell, row or section of a collapsed-border table has its own style in the tree:
borders with the widths layout used and no color, so painting draws only the edges. `HIDDEN` in `Fragment.edges` marks
rows and cells removed by `visibility: collapse`; they keep their place because scripts can still ask for their
rectangle. `position-visibility` hides boxes the same way.

**Columns are laid out as one long strip.** Blink lays out column by column, passing a break token. Here a row of columns'
content is laid out once in a strip one column wide, each column a stretch of it (`Work.strip`); where something may not
be cut, the rest starts at the next column's top. At the end `slice.blood` turns the strip into one piece per column, side
by side. A box spanning columns gets a fragment for each, with `CONTINUES` in `edges` where it goes on, as inline boxes on
several lines have. Balanced column height is a search: a first unbounded pass gives the content height, further passes
stretch columns until everything fits, reusing first-pass boxes no column ends inside (`reuse.blood`), so three columns
cost little more than one.

**What has rows is cut afterwards.** A flex container, grid or table is laid out in one piece first. If a column ends
inside it, `pages.blood` walks its rows and moves down what may not stay, back to the last good break if a break would
fall badly. An item or cell containing a column end is laid out again in place (`relay`), as part of the strip. Nested
columns know where the outer ones end and make a row for each. Absolutely positioned boxes wait until the columns around
their containing block are done, then are cut themselves (`positioned.blood`). The height search still counts them: each
pass lays them out where they would go and asks their height and shortfall (`demand_of_positioned`), since in Chromium a
column too low for them must grow.

`Tree.column_rules` has one rectangle per line between columns (`column-rule`), sorted by container fragment; they can't
come from the fragments, since an empty column still has a line.

**Vertical text is laid out as horizontal.** Blink asks for inline and block sizes everywhere; ours know one direction, `x`
along lines and `y` between them. So before layout, `turn_boxes` (`engine/layout/turned/turn.blood`) gives each box in
vertical text a style with sides, sizes and overflow swapped (`engine/style/turn.blood`), and `flatten` turns each
rectangle back with `to_page` when writing fragments. Fragments are always in page directions, so later readers need no
second case; only line-related code and scroll origin ask for the writing mode. A page without vertical text pays one
look at its styles, and the lists below stay empty.

- **Two directions per box:** `Boxes.faces` is how the box is seen (the enclosing block's writing mode), `Boxes.frames` how
  its content is.
- **Two rows where they differ:** the outer row (`TURNED`) looks like any box to its parent and only lays out the inner one,
  its core, which holds the content. If one is vertical and the other not (`ACROSS`), the core's available width and
  height swap. In the tree both are one fragment again.
- **Paint reads the page's own styles:** layout sees the turned `BoxNode.style`; fragments get the style from
  `Boxes.upright`. `Boxes.on_first` holds turned `::first-line` styles.
- **Lines have a central baseline** in `vertical-rl` and `vertical-lr` unless `text-orientation` is `sideways` (`centered`
  and `centered_font` in `inline/line.blood`). Paint turns the text with the page.
- **Upright letters** depend on the font set (`nt.text.Orientation`), as in Blink, so shaped words are keyed by it. Text
  splits where letters start standing (`orientation_run`), and such a run (`Run.upright`) is shaped top to bottom with the
  font's vertical metrics, or its height without them. Paint turns these back.

When such a page changes, results are reused as always, but the tree is rewritten rather than patched.

**Scrolling needs no layout.** Layout ends with a list of scroll containers and their range (`engine/layout/scroll.blood`).
Scrolling one moves the fragments directly below it, so painting, hit testing and geometry read final positions and know
nothing of offsets. The viewport is the exception: content stays at its document position and the window moves over it,
so a full-page picture and a scrolled one are the same drawing. Fixed boxes move with the window; sticky boxes are placed
again after each scroll. A snapping container is the one thing that waits for a frame: each frame re-measures its snap
areas (`engine/page/snap.blood`), used by scrolls until the next.

A layout can move what a scrolled container shows. Just before it, the page picks an anchor among the old boxes, and after
it scrolls by as much as the anchor moved (`engine/page/anchor.blood`). Pages not scrolled down pay nothing.

## 5. Memory

### How do you build a tree without pointers?

A DOM is a graph: parents, children, siblings, styles, layout objects and JavaScript wrappers refer to each other. Blink
uses a garbage-collected C++ heap. Blood has single ownership and no shared references, which turns out to be a better
answer.

**One owner per table, 32-bit ids for every reference.** `Doc` owns a `Vec` of 32-byte node records; a reference is an
index.

- An id is half a pointer, and tree neighbors are often memory neighbors.
- Freeing a page frees a few large buffers; nothing is traced.
- Ids can go stale, but not within one step: slots are freed only after the change log drains. Across steps, code holds a
  `NodeRef`, whose generation is checked.

**Attributes are columns too.** An element with attributes has one 32-byte row in `Doc.elements`; its attributes lie side
by side in a second column, 12 bytes each, with values in one text (`engine/dom/attrs.blood`). A new element needs no
allocation, and 100,000 elements with four attributes take 20 MB instead of 36. Replaced values leave waste, compacted once
it exceeds half.

**JavaScript reads these columns in place.** With each DOM call's answer the engine lends its nodes, elements, attributes
and values, plus the nodes of a list the call concerned. Until the script calls the engine again or ends, nothing can
change them, so C++ alone answers `nextSibling`, `className`, `getAttribute` or `list[i]`, for any member with a letter at
`nt.script.Member`. Tag names and `class` values are atoms, which never change text, so C++ keeps one JavaScript string per
atom a script has read and drops them with the page. Other values become a new string each time.

**Trees inside trees.** Template contents and shadow roots are separate trees pointing to their host, which points back.
Plain walks (`next_in`, `next_after`) never cross that link, so style and layout follow it on purpose. Lifetime code does
cross it: `free`, `has_wrapper`, the cycle check in `insert`, and `group_root`, the node naming a wrapper group.

Styles use the same idea: a `Style` is eight ids of interned groups, so equal groups exist once and comparing styles is
comparing eight numbers.

### Who keeps a node alive?

A script can hold a detached node whose listener refers back to the script's objects. If V8 and Blood both hold strong
references, nothing is freed; if either is weak, something is freed too early. So one side decides: **V8**. Each tree has
one anchor object in V8; every wrapper points to its tree's anchor, and the anchor to all wrappers. A tree's wrappers live
and die together, listeners and closures included, and V8's collector sees every cycle.

- The document tree's anchor is held by the global object.
- Attaching or detaching a subtree moves its wrappers to the other anchor (`Js.regroup`).
- Listeners hang on the wrapper they were added to (`Js.keep_on`), never on a root handle (`Js.keep`), which would keep a
  detached tree alive through its own listener.
- Events, lists and other non-node objects work the same way without an anchor: V8 reports a dead wrapper and Blood frees
  the row (`Js.take_dead_objects`).
- A node a script puts into another page's document (`engine/script/strangers.blood`) can't keep its number.
  `Page.pack` describes the tree as text and places in a list, `Page.unpack` builds it there, and `Js.tree_moved` points
  the wrappers at the new nodes, so both pages' scripts keep their objects. Listeners, control values and shadow trees
  move too. A custom element keeps its class through `Page.brought`, naming the defining page. `Js.home` tells whose an
  object is.
- Events and ranges move the same way with `Js.object_moved`. An observer of another page's nodes has a stand-in there that
  reports to it.
- When an anchor dies, V8 queues the tree's root and Blood frees it later (`Js.take_dead`).
- A detached tree no script touched has no wrapper and is freed at once.

## 6. Crossing into C

### The rule

**Never hold the page while JavaScript can run.** `node.click()` runs listeners that call the DOM again; if Blood still
held the page, that call would find it taken. So a binding takes the page, works, puts it back, and only then runs what
the work caused.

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

Package order enforces it: `nt.page` can't name `nt.script`, so it queues a `Task` instead of running JavaScript. Get it
wrong and `Handle.with` answers `None` rather than corrupting memory.

### The rest of the boundary

| Topic | Decision |
|---|---|
| Bindings | A table of interfaces and members, one C++ callback, one Blood `match`. No C++ per method. Hot getters read the node table through a V8 fast call: 7 ns against 10 for a plain callback, before the page handle's 20 |
| Strings | UTF-8 in Blood. ASCII, the common case, copies straight into V8. A lone surrogate becomes U+FFFD and is recorded in the ledger |
| Offsets | The DOM counts UTF-16 units, so bindings convert. ASCII text needs no conversion |
| Page handle | A `u64` from `std.hot`, checked for type, thread and reuse. It costs about 20 ns a call on our Linux test machine |
| Skia | One call per tile with the whole display list as bytes. No call per shape |
| Fonts and images | Skia and HarfBuzz own them. Blood holds ids |
| Pixels of images | Skia's side keeps the files, and decodes while it draws, at about the size drawn. Up to 32 MB of pixels stay for the next drawing |
| Images with `loading=lazy` | They wait until they are less than 1250 px from what the window and the scroll containers show, as in the full Chrome. (`chrome-headless-shell`, which Playwright starts by default, takes 3000.) A frame looks for them only after a layout or a scroll (`engine/page/lazy.blood`). A picture of the full page does not load them, in either browser |
| TLS and HTTP | macOS's own libcurl with the system's trust store, loaded by the first request so that a page from a file pays nothing. It follows no redirects and keeps no cookies: `nt.net` does, because interception and the request log need every step. Blood's TLS is unaudited, so page traffic never uses it |
| `crypto.subtle` | BoringSSL at the commit that the pinned Chromium uses, behind `nt.script.Ciphers` (`native/crypto`): RSA, elliptic curves and AES. Keys cross as PKCS8 or SPKI bytes, so the C++ side keeps nothing. Digests, HMAC, HKDF and PBKDF2 are Blood's |
| Memory | Whoever allocates frees. Buffers are lent for one call |
| Unsafe | `std.Unsafe` only in `native/*`, C and C++ only there too |
| Assembly | None now. Five routines were measured on the M1, and none made a whole step faster. One that does goes in `native/`, and the next section says what stands beside it |

Where assembly may pay: scanning HTML and CSS bytes, comparing images, PNG filters, pixel format conversion. Try Blood's
`std.simd` first. V8 and Skia carry their own.

### What if the next machine isn't a Mac?

We ship for one machine, an arm64 Mac, and tune only for it; other chips and systems come later. The expensive part of a
port is never the assembly but the unwritten assumption: a loop that needs 128-byte cache lines, a folder name in the
middle of layout code. So we don't write less for the Mac; we keep it findable:

```mermaid
flowchart TB
  E["engine, agent: pure Blood, no system and no chip"] --> S["a small service or C header"]
  S --> F["the fast one: VideoToolbox, arm64 assembly"]
  S --> P["the portable one: Blood or plain C"]
  T["one test"] -. "same input, same result" .-> F
  T -.-> P
```

The portable version says what is correct, lets Linux test everything above it, and is the first version on the next
machine.

| What depends on the machine | The interface | On the Mac | The portable one | What must be equal |
|---|---|---|---|---|
| Assembly, once we have some | A C header in `native/` | arm64 | plain C | Every byte |
| SIMD | `std.simd`, up to 32 bytes wide | NEON, by the compiler | A loop over single values | Every byte |
| Raster | `nt.paint.Raster` | Skia on the CPU | The same. `Raster.Plain` only fills rectangles, for tests | Every pixel, also from a GPU that joins later |
| Video | `nt.capture.VideoEncoder` | VideoToolbox | `VideoEncoder.Plain`, which doesn't compress | Size, times and number of frames. Lossy pictures differ |
| Waiting | `native/poll/nt_poll.h` | kqueue | epoll | Which events come |
| HTTP and TLS | `nt.net.Fetcher` | The system's libcurl, and `nt_http.c` for loopback | The same | What the page gets |
| Installed fonts | The font calls in `nt_sk.h` | CoreText | fontconfig and FreeType | Only the rules. The fonts are others |
| Sandbox, key store, folders | `native/guard` | Seatbelt, Keychain | None, and a key in a file | Nothing. It must say what is missing |

**The machine is chosen at build time**, by `Link` in `package.blood`, `@target(os: ...)`, `std.os.target()`, or `#if` in
C, since Blood tells systems apart but not chips. So the M1 pays nothing: no function table, no check in a loop; the price
is one build per kind of machine. If one build must ever serve chips with different instructions, as x86-64 may need,
choose once at start, and per call over a whole buffer.

Three things look like machine details and need care:

- **What pages see.** User agent, default fonts and text weight are the Mac's on every machine, because Chromium on the Mac
  is the reference, and Chromium itself looks different elsewhere. They belong in tables with a column per system, not in
  conditions.
- **Floating point.** arm64 compilers fuse a multiply and add into one step that rounds once instead of twice.
  `native/deps/build.sh` turns that off for C++, since one bit can move a pixel.
- **What we rely on:** 64-bit addresses, little-endian numbers and threads. Not page size, cache line size or unused
  address bits.

## 7. Correctness

Authority: the pinned Chromium, then the standard, then our taste.

1. **Port, don't invent.** Layout and paint follow the Blink files named in each package's comments, with `LayoutUnit`
   arithmetic and the same rounding at the same points. Two correct layouts that round differently are a pixel apart,
   and one pixel is a failed comparison.
2. **Compare structure before pixels.** The harness checks computed styles, then boxes, then pixels; the first level that
   differs is where the bug is.
3. **A tolerance is a debt.** Each names its reason in the harness.

## 8. Safety

Pages under test are mostly the user's own but load third-party code, so treat them as hostile.

- On macOS the process runs sandboxed, and passwords stay in a second process no page code reaches.
  [Sign-ins](sign-ins.md) has the design and what is built.
- Page-derived keys use `std.SecureMap`. Nesting, node counts and list lengths are bounded.
- Arithmetic on page data saturates (`Lu`) or wraps on purpose; an overflow trap ends the context.
- A page can replace every function our JavaScript calls, so what it may not know never gets there. The real head and
  body of a cross-site answer stay in `engine/script/truths.blood`; a `Response` holds only a number for them, which the
  Cache API and service workers pass back. For the same reason each operation checks for itself whose cache,
  registration or request a number means.
- V8 is built with pointer compression and its own sandbox, as in Chromium (`native/deps/v8`). The process boundary is
  still the only strong defense, and all contexts of a browser share one process, so contexts that must not trust each
  other need separate browsers.
- Blood is pre-alpha with known gaps in its ownership checker. CI pins one version, and the risky pieces, parsers and the
  page handle, get fuzz tests.

## 9. How to think about changes here

Ask these in order; they settle most arguments.

1. **Must it be the same code as Chromium, or only give the same answer?** Same code: wrap it. Same answer: port it.
2. **Who owns this data, and for how long?** If the answer has an "or", use an id.
3. **Can JavaScript run in the middle?** If yes, split the step in two.
4. **What happens on the second frame?** A design fast once that rebuilds everything on a hover is slow, because agents
   mostly make small changes to a loaded page.
5. **What will an agent see when this is missing?** A ledger entry is acceptable; a wrong pixel without one is not.
6. **Would I have to look for this on another machine?** If it is only true on a Mac, it belongs behind an interface in
   `native/`, with a portable version beside it.
