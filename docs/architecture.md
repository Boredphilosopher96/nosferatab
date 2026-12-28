# Architecture

Companions: [agent surface](agent-surface.md), [sign-ins and the sandbox](sign-ins.md), [compiled scripts](compiled-scripts.md),
[warm starts](warm-starts.md) (a design only) and [performance](performance.md). The interfaces themselves are code: each
package's contract file is named below, and the code wins where this text lags.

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
  It names the elements whose computed styles differ, and the boxes where the two layouts first part.
  It is optional and off by default.

### How close are we?

| What | State on 27 December 2026 |
|---|---|
| Harness fixtures | All boxes and computed styles are equal. On Linux 182 of 192 pictures are, and the harness shows what differs in the rest |
| Web platform tests | 94.5% of the counted files that the pinned Chromium passes over HTTP. `harness/wpt/expected.json` holds them |
| Whole apps | Grafana's and Superset's own Playwright suites run. Their failures are compared with Chromium's one by one |
| WebGL 1 and 2 | Equal to Chromium's software drawing in every pixel of the map and chart libraries we tried |
| Not there | WebRTC, `MediaRecorder`, Web Audio, MediaSource, decoded video, WebGPU. `window.print` does nothing. The ledger reports them |

The checks that CI holds are the figure to trust, not this table. Two risks stand out:

- **Skia versions.** Skia is compiled from the commit and with the settings of the reference Chromium
  (`native/deps/skia`). Both decide the last bits of curves, blurs and blending. When the reference moves,
  `lock.txt` and `config.h` have to move with it.
- **Font selection.** Chromium asks CoreText and then applies its own rules. Our text layer must
  apply the same rules, not just call the same API.

### Why software raster?

A GPU is faster at pixels but not at *reading them back*, and reading them back is all we do. CPU
raster also repeats exactly from run to run, starts without a GPU context, and takes less
memory. The reference Chromium runs the same Skia CPU code, so equality is a fair test. If large pages
prove slow, Metal can be added behind the `Raster` service, and the CPU stays beside it.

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

**The goal is half of Lightpanda's memory: 17 MB for 10 pages, 68 MB for 50.** On the M1 Max, a process
that has run one script takes 5.8 MB. Another V8 isolate takes 1.7 to 2.0 MB, and another context
inside an isolate about 0.3 MB (that one measured on Linux). So a page can't have its own process, and
most pages can't have their own isolate either.

| Isolation | What a context has to itself | 10 contexts | 50 contexts | A crash in our code ends | A page stuck in a loop stalls |
|---|---|---|---|---|---|
| `process` | Process, thread, isolate | 83 MB | 415 MB | Itself | Nobody |
| `thread` | Thread, isolate | 27 MB | 113 MB | Itself | Nobody |
| **`shared`, the default** | Its page and its JavaScript globals | **16 MB** | **56 MB** | Itself | The other pages of its lane |
| *Lightpanda, measured* | *Process* | *35 MB* | *136 MB* | | |
| *Chromium, measured* | *Process, partly shared* | *432 MB* | *1,974 MB* | | |

Only `shared` is built. The other two are what we decided against. Our figures add up measured parts, with
0.3 MB for a page of 1,000 elements and 1.5 MB for fonts. V8's
own part of `shared` was then measured on the M1 Max, with a collection when a page has loaded and
compressed pointers: 5.2 MB for 1 context, 10.1 for 10 and 32 for 50. That leaves us about 6 MB at 10 and
24 MB at 50 for everything else. The totals become a promise only when `lanes` measures them.

A **lane** is one thread with one V8 isolate and up to 64 contexts. A context stays in its lane,
since V8 objects can't move between isolates.

**Which lane does a new context get?** One that has nothing to do and holds fewer than 64. If there is
none, a new lane, up to one for each performance core, and then the one with the fewest contexts. So ten
agents that mostly think share one lane, and ten that open pages at once get up to eight on an M1 Max.
Under full load we use more memory to stay fast: a lane costs 2 to 4 MB. One without contexts ends after
a second, except the first. A context can't change its lane, so pages that opened one by one and then all
load at the same moment still take turns.

### What happens when a page opens a page?

`window.open`, a link with a `target` or a form makes a page in the same context, so in the same lane,
the same `nt.driver.Browser` and the same isolate. Three things follow from that:

- **Who numbers it?** Drivers number the pages that they make, and nobody can ask them in the middle of
  a script. So each context has 16,384 numbers of its own above `0x8000_0000` (`own_pages` in
  `app/lane.blood`), and the browser tells the front end about the new page with the event `Opened`.
  Agents count their pages in the order in which they see them, so there it simply takes the next number.
- **When may it run?** At once for an agent. For a CDP client the page is `held`: it loads nothing until
  the command `Release` comes, which the server sends when every session that waits for the debugger has
  let go. Routes and init scripts are in place by then.
- **What do two windows see of each other?** They share one table, `nt.script.Windows`: names, openers,
  origins and storage. A window of another page is an object with the interface `OtherWindow`, which looks
  up each global in the other page's own context, or refuses if the origins differ. Nobody holds the table
  while a script runs, and microtasks wait until no script of any page is on the stack.

A browser has at most 256 pages. After that `window.open` answers `null`, and the ledger says why.

### Where do downloads go?

An answer that Chromium would save (`nt.net.Head.is_file`) turns into a stream as soon as its headers are
here, however large it is. It leaves its page and becomes a `Download` of the `Browser`, which writes the
pieces as they come and goes on when the page closes. Links with `download` start such a request themselves.

**A page chooses the name, the driver chooses the folder.** `nt.net.file_name` cuts everything out of the
name that could lead elsewhere, by Chromium's rules, and the file is called by a random number until it is
complete. Without `Browser.setDownloadBehavior` nothing is written: the driver hears of the download, and that
it was canceled.

### Who waits for the drivers?

**Ten lanes and one port: how does a command reach its lane, without a thread in between that costs every
command two changes of thread?** The answer in `app/hub.blood` is that there is no thread in between. What
lanes share is behind one lock: the sockets, the protocol's state and which lane has which context. A lane
takes its commands there and sends its own answers.

One thread at a time also waits for the sockets, by holding the `Door`. A lane without work takes it, so
an agent that sends one command after the other always finds its own lane at the door, and nothing changes
threads. When a lane goes to work it leaves the door behind, and three things can happen:

| Meanwhile | Who takes the door |
|---|---|
| The work takes less than 0.3 ms, as most does | The same lane, when it is back |
| Another lane has nothing to do | That lane, when it falls asleep |
| The work goes on | The **porter**, a thread without pages, when nobody has looked at the sockets for 0.3 ms |

So the browser answers and opens pages while every lane runs a long script, and it ends within 0.3 s of
being told to. The porter costs a stack. While commands come it wakes up by itself after each nap, because
waking it would cost every command two changes of thread. With one lane it naps for 2 ms, since nobody else
could take a command earlier. `tools/lanes-test.mjs` runs twelve agents at once, some of whom
crash their pages or close them half way, over a socket and over the pipes of Playwright.

**What does `alert` do to a lane?** It has to stop the script in the middle, with V8 and the context's
room taken. So the lane waits right there (`app/desk.blood`): it hands the hub all the page has told so
far, with the dialog last, and sleeps without a lock. Another thread at the door brings the answer. If a
driver closes the page or goes away, the protocol's state cancels the dialog, so the lane needs to know
of only one way to wake up. The browser's own end is the other. What came for the lane meanwhile keeps its
order and is done afterwards. The wait doesn't count for the script's time limit.

While a dialog is open, **the other contexts of its lane wait too**. New ones go to other lanes. In
Chromium they would go on. Once every lane waits at a dialog, new contexts wait as well. A driver's test that answers its dialogs doesn't notice, and one that opens a
dialog in one context to work in an older one can hang, if they share a lane. `beforeunload` holds up only
its page, since no script waits for that answer. Without a driver that has the `Page` domain on, and over
MCP, dialogs close at once and the page's log has their text.

**Why not one thread for the sockets?** It is simpler, and each command would wait for two wake-ups, 10 to
50 µs each. An evaluation takes about 200 µs in all. **Why not a lock around everything?** A page's work
holds no lock, so ten pages take as long as one while there are cores.

### What if one page misbehaves?

Sharing must not change a test's result. Each way to misbehave has its own answer:

| A page | What happens | Neighbors in the lane |
|---|---|---|
| Trips a failed check in our Blood code | The command answers `crashed` with the trap. The context is closed | Go on |
| Loops forever | In `mcp` a watchdog stops the script after 15 s of real time without a pause, or after `--script-limit`. Under Playwright and `serve` it runs on, as in Chromium, until its page is closed. The page goes on with its next task, and the agent reads which line it was | Wait. The wait does not count against their timeouts or their virtual time, and their replies report it as `stalled_ms` |
| Fills the JavaScript heap | V8 warns near the limit. We raise the limit once, stop the running script and close its context | Go on, unless the memory isn't given back. Then the lane ends |
| Opens a dialog | Its script waits for the driver, or not at all when none listens | Wait, as above |
| Stops at a breakpoint | Its lane waits, as Chromium's does | Wait, as above |
| Makes V8 or Skia crash, or overflows the native stack | The process ends, and with it every context | End too |

The last row is the real price of one process. V8 and Skia are the most tested code here, but someone
who tests hostile pages, or needs a run that nothing can end, uses `process`. Then a small front door
starts one child process for each context. Timing is steadiest with `thread`, because no neighbor's
script or garbage collection can delay a page. A single context can ask for a lane of its own when it is
opened (`exclusive`), which is right for measuring a page's performance.

**How can a trap end only one context?** In a program, a failed check ends the process. In a *library*,
Blood catches it at the exported function, which returns zero to C and leaves the trap's code. We tested
this on Linux and on the M1 Max: 200 of 200 traps were caught, also inside the thread pool and under a C
callback, while other threads kept working. So `tools/build.sh` links a small C `main` with Blood built as
a library, and every turn of a context is an exported function (`program/calls.blood`). `chrome://crash` trips a
check on purpose, and `tools/crash-test.mjs` uses it. A program from `blood build` ends at the first trap.

- Under V8, a trap inside `host_call` returns to the C++ callback, which terminates the script. No
  C++ frame is skipped.
- `defer` does not run, so the memory of the interrupted call leaks. The page itself lives in a
  `std.hot` slot, marked as broken and never opened again. A process that has leaked 64 MB takes no
  new contexts and is replaced when its last one closes.
- Entering costs about 6 ns.

**V8 and the system's fonts start late.** A lane starts V8 when a page has script or an agent
evaluates some, and builds each interface when a script first names it. A static page never pays for
it. A world, which is V8's context, is only noted when it opens, and `make_ready` sets it up before its
first script. The first system font costs 5.8 ms, so the text layer asks for it on its own thread while the
page loads, and only if a page uses one. Nothing lists all font families, which costs 18 ms on a Mac with
2,800 faces.

**Where does the latency of a new page go?** The front door accepts connections before anything else
starts. V8 starts on the first lane right after. An idle lane keeps one finished blank page, globals
included, so that opening a page finds it ready. It also collects V8's garbage then, when nobody waits. The empty
pages that V8 keeps in reserve after collections go back to the system in the same moment. While a page opens, V8
puts off collections of the whole heap, since what a first render makes mostly stays.
One command can carry a list of commands and answer once: a CDP client spends more time on its eleven
round trips than the engine spends on a small page. Style sheets and scripts that several
contexts load are parsed and compiled once: the parsed sheet is shared by all lanes, the compiled
script by its lane.

**Who compiles a page's scripts?** Build tools cut an app into ten or more files, and the largest take 50 ms
each. A lane that compiles them one by one reads no answers meanwhile either. So other threads compile files of
16 kB or more as they arrive, the longest first, and the lane goes on with whatever else is there. A page of 12
files with 4 MB loads 60 ms faster this way on 4 cores. The lane never waits inside a script: what isn't begun
when a script needs it, or still under way, it compiles itself. A thread in the middle of a file may itself wait
for a garbage collection, which only the lane can do. What nobody comes for goes when a page closes, and beyond
32 MB of source. Nothing is compiled ahead that the lane has compiled before, or has bytecode for.

### Threads

| Thread | Owns | Talks by |
|---|---|---|
| Porter | The sockets while lanes work | The hub, behind a lock |
| Lane, up to 64 contexts | Their pages, V8, style, layout, building display lists | Calls |
| Compiler, up to 6 for the process, only while there is something to compile | One script each, until it is done | A queue behind a lock (`nt_v8_ahead.cc`) |
| Raster, one per performance core, shared by all lanes | One strip of pixels. Each reads the finished display list, draws a strip and hands it to a sink | `PoolTasks`, disjoint slices |
| Network, one per lane that uses it | Nothing. It goes on with requests (`native/tls`) when the lane hasn't looked at its answers for 4 ms, as while a script runs. Otherwise the lane does that itself | A lock, and a queue of `nt.net.Event`, bounded so that a fast download waits for the page |

**Why does the lane read the answers itself?** An answer that another thread takes costs two changes of thread
before the page sees it, 10 to 50 µs each, and a shop page has seven. The lane sleeps on `nt.poll`, a small
layer over epoll and kqueue. The sockets of requests are a set of their own in there, so the lane wakes up when
one has something and reads it with its next turn.

**And why not libcurl for everything?** Most pages under test come from the same machine without TLS. For
such requests `native/tls/nt_http.c` speaks plain HTTP/1.1 itself. That saves about 130,000 instructions for
each, since libcurl does much that they don't need and asks the system several times whether there is news.
Everything else goes to libcurl: other machines, TLS, WebSocket,
proxies, and requests whose headers change how they are sent. A page that needs none of it doesn't even load
libcurl. Both send the same request and give the same events.

**Who unpacks an answer?** We do, for both ways, in `native/tls/nt_unpack.cc`: gzip and deflate with the system's zlib,
Brotli and Zstandard with the decoders of the pinned Chromium, built by `native/deps/build.sh`. Before, libcurl
unpacked its answers itself, and macOS's is built without the newer two. So a server sent our pages more bytes than Chromium's, and a file
came under another name in caches that go by `Vary`. As in Chromium, only https and the same machine are asked for them.

**What happens when an answer comes faster than the page reads it?** Its pieces wait in a queue, and beyond a limit the
socket has to wait. libcurl offers to keep the piece it is handing over (`CURL_WRITEFUNC_PAUSE`), but it loses that piece
when the server closes the connection meanwhile, and reports success. So we always take the piece, and pause the
socket once libcurl's turn is over. A page with 8 MB that its scripts haven't heard of yet doesn't look for more.

### Scripts without an end

**How can `while (true)` cost an agent one answer, and not the browser?** JavaScript can't be interrupted
from its own thread. So one more thread, the watchdog (`nt_v8_watch.cc`), looks after all isolates.
Entering and leaving V8 counts up a number, odd inside and even outside. If the watchdog finds the same odd
number until the limit is over, it interrupts that isolate, which notes the script, line and function
before it unwinds. This costs a script two plain writes, and the thread sleeps while nothing runs. Time at a
breakpoint or waiting for the network doesn't count.

Page time then moves on by the limit. Otherwise a timer that hangs every 10 ms could hold a command with a
timeout of 5 s for hours.

**And a loop that waits for time to pass?** With virtual time, `while (performance.now() < end);` would
never end, because time stands still during a task. After 4,000 reads in one task, each further one moves
page time on by 0.1 ms. That counts reads and not real time, so every run gives the same. `Date` and
`performance` follow this one clock: V8 asks its platform for the time, and the shim asks the page. The
price is that the `Date` of a page that nobody uses falls behind the wall clock until it loads anew.

### Workers

**How does a worker run without holding up its page, and still stay in step with a test's clock?** Pages
use workers so that computing doesn't block them. A test, however, needs both to see the same time, and
"the page has settled" must mean that its workers are done, too.

So a worker shares no objects with its page. It has a global scope, an event loop, timers and requests of
its own (`nt.script.Host`, with an empty page that only knows its address), and starts with copies of what
it needs: address, name, viewport, key. After that the two exchange letters, which hold no JavaScript
handle, no object number and no node:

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

- A message is what V8's serializer wrote, plus the buffers that moved. It belongs to no isolate.
- V8 can't clone a `Blob` or `File`. When it stops at one, the message is written again with a stand-in for
  each, and their bytes go along as a second clone. Messages without blobs pay nothing for this.
- A channel has two ends. Each has a queue, and knows the inbox of whoever holds it. `MessagePort` and
  `Worker` are both such an end. Moving a port only changes the inbox. Its queue stays, so no message
  gets lost on the way.
- Errors, the end of a worker and gaps for the feature ledger are letters as well.
- The clock belongs to the page. With virtual time it jumps only when the page and all of its workers
  wait.

**Where does a worker run?** That depends on the page's clock. With virtual time, runs must repeat exactly,
so page and worker take turns in a fixed order. In real time, as for Playwright, a worker gets a thread:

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

The page's lane leaves what the worker needs to know as a `Seed`, and `app/crew.blood` starts a thread from
it. Beside letters, the two sides share one small record, the `Remote`: whether the worker has something to
do, so that "the page has settled" still covers it, and whether the page wants it to end.

**Whose network is it?** The page's. A worker sends the page's cookies, and a driver sees its requests among
the page's. So the session of a browser context is behind a lock that both threads take for some
microseconds, never while they wait. Whoever finds an answer for the other thread wakes it.

**And whose databases?** The page's, too. A worker is one more tab of the context's store, which a lock
guards. The store remembers which threads wait for a database, and whoever frees it wakes them.

**How does a worker end when its script doesn't?** The page's lane tells V8 to stop it, from outside. A lane
waits for its workers before it closes its connections, which they use. `tools/workers-test.mjs` closes
pages while their workers compute, load and start.

Workers that a worker makes share its thread.

**Who hears a worker?** Its uncaught errors always go to the page, for `logs`. What it writes to its console
costs something only once somebody listens: the page then tells its workers so (`engine/script/ears.blood`),
and each of them, however deep, sends its lines straight to the page's inbox. A CDP client that attaches to
workers gets a target and a session of V8's inspector for each, as in Chromium. Protocol messages travel as
letters, too, and a worker can be held before its first script until the client has set up its session.

### Service workers

**Who owns a worker that no page owns?** A service worker answers for all pages of its origin and lives on
when any of them closes. So it can't hang on a page as a dedicated worker does. Each browser context has
a *fleet* (`engine/script/fleet.blood`) with the registrations, the versions of each script and their
states, the pages and workers that they control, and the errands that are due: register, update, unregister.

**Where does it run, and who runs it?** In the lane and the isolate of the pages, as a host of its own.
The fleet has no loop. Whichever page has its turn also gives one to the fleet, which then goes one step
on: an errand, or one task of one service worker. That has three consequences:

- A test can wait for it. "The page has settled" includes what service workers have to do.
- Time goes on for a service worker while any page runs, and stands still when none does.
- One that computes for a second holds up its pages. In Chromium it has a process of its own. The move of
  workers to their own lanes, above, will end that here as well.

**How long does it live?** Until the last page of its origin has closed. The fleet keeps the text of the
script and of what it imported, so the next event starts it again, with fresh globals. Chromium stops an
idle one after 30 s, so scripts have to cope with that anyway. Registrations end with the browser context.
A profile keeps caches but no registrations: a page registers its worker again at its next visit.

**What does a request cost?** Nothing, without a service worker: the network session asks whether two
lists are empty. With one, a request goes this way:

```mermaid
flowchart LR
    P[Page] -- request --> S{Session: is the page controlled, or the address in a scope?}
    S -- no --> N[Network]
    S -- "yes: held back" --> F[Fleet] -- "news: fetch" --> W[Service worker]
    W -- "respondWith: head, then pieces" --> S2[Session] -- answer --> P
    W -- "no answer of its own" --> N
```

The session (`engine/net/handed.blood`) keeps the request all the time. It checks whether the page may have
what the worker answers, follows redirects, and tells the driver's request log, as for any other answer.
So a page, a font or an image can't tell the difference, and a stream arrives as it is made. What the
worker fetches itself counts as its own and never comes back to it.

What pages see of all this is a mirror in JavaScript (`service.blood`). Each change is a letter, and so is
each answer to a question, so attributes, events and promises change in the order in which things happened.

### Shared workers and channels

**How do two pages find each other, when nothing is shared between them?** A `SharedWorker` serves every
page of an origin that names it, and a `BroadcastChannel` reaches pages and workers alike. Both need one
place to look, and the two places differ, because different threads look there:

| | `SharedWorker` | `BroadcastChannel` |
|---|---|---|
| Who looks | Only pages, which are all on the lane of their browser context | Pages and workers, on any thread |
| Where | A `Run` in the lane's `Hosts` (`engine/script/shared.blood`) | The `Air`, behind a lock (`engine/script/broadcast.blood`) |
| By what | Context and origin, address, name | Context and origin, name |
| What goes there | A connection: a message with a port | The message, copied for each listener as bytes |

An origin without a name, such as that of a `data:` worker, has a place of its own that nobody else finds.

**Who owns a shared worker?** All of its pages do, and it ends with the last one. It is the same kind of
host as a dedicated worker, on a thread of its own or, with virtual time, in the lane. There any of its pages
gives it turns, since the others may be asleep, and its clock only goes forward. Its letters go to a desk
that no page owns. Whichever page has a turn next passes them on: a failure to load to all pages, and errors,
console and gaps to the first of them, for agents. When that one closes, the next takes its place. CDP clients
see a target of type `shared_worker` below the browser's session rather than a page's. It is that first
page that tells of it, so it becomes a new target when the page closes. Chromium keeps the old one.

**Can a message get lost while a page closes?** A sender hands out all copies while it holds the `Air`, and a
host leaves the `Air` before it closes. So what arrives is read or freed, and never left behind. A page that
uses neither pays for three more names on its window, and V8 makes those when a script asks.

### Frames: pictures, video and live view

**How does video cost no more than drawing?** A full RGBA frame is 3.7 MB at 1280x720, and a recorder
would copy it at least twice. So there is no full frame. Raster threads draw a strip into a small
buffer and lend it to a **sink**, called from several threads at once with disjoint strips, whose `y` and
height are multiples of 16. For video a strip is cut into cells of 256 by 64 px, and the sink gets one
cell at a time.

| Sink | What it does with a strip | What it keeps |
|---|---|---|
| PNG | Compresses it as its own block | Compressed strips, with a hash of each, until the browser rests |
| Video | Converts its cells to NV12 in the recording's own copy | That copy and two or three pixel buffers, 1.4 MB each, only while recording |
| JPEG, for CDP's screencast, which Playwright records from | Compresses the runs of about 128x16 px whose pixels changed, each with its own restart marker | Compressed strips, with a hash of each run |
| Compare | Compares it with the same rows of the baseline | The differences |

- **Sticky and fixed boxes and what a box scrolls have tiles of their own.** Chromium draws them apart from the page,
  and so does what lies over them. `engine/paint/sheets.blood` deals the list out like its compositor, for which
  `nt.layout` tells when a box sticks (`Tree.sticking`). The raster starts new tiles at the corner of each `Sheet`.
  A box with an animation of a transform, opacity or filter that runs, is paused or still fills is a plane of its own, and
  an image in a sticky, fixed or scrolled box counts from that box's corner (`List.corner`).
- **Screenshots draw and compress only the parts that changed** since the tab's last one. A part is a piece of 32 rows
  of a row of Chromium's tiles, and its pixels are the same whether or not the rest is drawn. Its hash also
  covers what other parts have to do with it: where sheets begin, all that is in a layer around it, and where
  each sheet's tiles start, which `List.settle` works out once. A page with filters has a single hash.
- **Unchanged cells are found before drawing** (`engine/paint/strips.blood`). Each cell has a hash of the
  operations that touch it. Equal hashes mean the sink reuses what it has. If all are equal, there is no
  new frame. For JPEG a cell is a whole strip, because it compresses whole strips.
- **A cell's pixels depend only on the page's state,** not on what changed before, so recordings can be
  compared by their pixels. Skia smooths a curve a little differently next to the edge of its canvas, so
  each cell is drawn on a canvas of its own, from a list of just the operations in its hash. Strips that a
  `backdrop-filter` looks at are drawn and compared whole.
- The encoder gets a copy of the strips that changed. Its own thread makes the next picture from them and
  from the picture before, which VideoToolbox may still be reading.
- The driver asks for a frame after a turn that changed the page, at most `fps` times a second of the
  page's own clock, and once for the last state. Frames carry that clock's time, so a page that rests
  costs nothing and a video under virtual time plays at the right speed.
- Encoding is asynchronous. Changed strips wait for it packed: a block that equals the row above is
  only marked. Up to 3 MB may wait, or 12 MB while the encoder starts, which takes 0.1 to 0.3 s. If more would wait, the next frame is skipped and counted, and the
  page never waits.
- A command's result is drawn after its answer has gone out, so an agent that pauses between two commands
  doesn't wait for the recording. A command that takes page time gets one frame at its end, and one for what
  was on screen long enough before that.
- In virtual time no frame is skipped. The page's clock stands still until there is room for the frame.
- A contact sheet is made from the video's own frames while recording, by averaging only the strips that
  changed. Up to nine small pictures are held, about 1.2 MB.
- A recording also notes a hash of each 64x64 px cell that changed, in `uuid` boxes of the MP4 file that
  players skip: 5 bytes a cell, 1.2 KB when all of 1280x720 changed, which takes 0.1 ms. Two recordings are
  compared by these notes, without decoding video. They are aligned by what they show and not by when, as
  `agent/capture/reel_compare.blood` explains. Only for the picture of a difference is one frame of each file
  decoded, by the `VideoEncoder` service.
- Screencasts are drawn at their own scale from the display list.

### What moves without a script?

How can a transition run when nobody calls anything? In a browser with a screen, a timer asks 60 times
a second whether something moved. Here the page's clock is the only input. `Page.set_time(ms)` moves
the document's timeline. `nt.style` works out from the time alone where each transition and animation
is, and marks only the elements whose moment differs from the one they show. The next update styles
those. So the same times give the same pictures, in any steps, and a page that rests costs nothing.

The event loop runs a frame when a script asked for one, when a style changed on a page with moving
styles, and when a transition or animation begins, ends or starts over with someone listening. It does
not run one for a spinner that nobody watches. A recording asks for every frame that looks different
(`watch_frames`). In a frame the timeline moves first, then come the events, then the callbacks of
`requestAnimationFrame`, and the styles last. What starts there has its time 0 there. `show` does the
same between frames, without callbacks, after each command of an agent.

Moving between pages has one history for the page and all its frames (`joint_history.blood`): a list of steps,
each with the entry every frame shows at that step. Every way to leave a document (a link, a form, `location`,
`history`, a meta refresh, an agent) first asks the documents concerned, outermost first, through the Navigation
API. Its rules are JavaScript that is compiled when a page first touches `navigation` (`navigation_js.blood`),
driven step by step from `navigation_api.blood`, so no page or realm is held while handlers run. A page that never
uses it pays nothing. When the first document arrives in a new frame or window of the same origin, the window that
scripts already hold stays, with what they set on it (`nt_v8_bequeath`).

A frame has a place in line, as in Chromium. It is due at the first beat since the last frame that the asking
task had not passed when it began. It waits for the jobs that were there before that, and goes before those that
came later: timers whose time came during a long task, and messages to ports that the task sent. After 100 ms
without a frame it goes before everything. `order` in `engine/script/loop_tests.blood` shows it case by case.

Moving values enter as one more step of the cascade: `compute` makes the style without them, which the
cache shares, and then puts them on top, below `!important` for animations and above everything for
transitions. Both kinds need the style of the element *without* them again and again, which is why the
two steps are apart. Every frame leaves a style behind that nobody needs. `Styles.sweep` collects them
when 2048 have piled up, so a long recording takes no more memory than a short one.

#### How does an animation follow scrolling?

How far the page is scrolled is known only after layout, but animations change layout. So each frame takes a snapshot
after its layout (`Page.follow_lines`, `engine/page/timelines.blood`): for each timeline, where it is, and which px of
scrolling are its start and end (`nt.style.Seen`). Until the next snapshot every animation and every script is told
that and nothing newer. If a snapshot moves boxes, the frame looks again, at most three times. The way of an element
through its scroll container, with what sticks around it, is `Tree.passage` in `nt.layout`.

In `nt.style` an animation with such a timeline has a `Line`. Its times are px of scrolling, not ms, so the timing model stays
the same, and scripts see percentages. Keyframes such as `entry 10%` have no place until a snapshot, and then get a key
set of their own (`settle_keys`). Timelines that scripts make are kept in `Page.lines`. A page without any of this pays
one comparison per frame.

### How does a page change its state with a view transition?

The old state must stay on the screen after its elements are gone. When the old state is captured, each element
that takes part is painted alone into a display list and from that into a picture (`Raster.keep_picture`), at
the scale of the window. The new state needs no picture: it is a plane (`PLANE_CAPTURED`) that is painted live where its
pseudo-element is. The `::view-transition` tree is ordinary pseudo-elements (`Pseudo.View`) with styles that `nt.page`
writes, so animating it is the work of the cascade and the animations that were there before.

`engine/page/view.blood` knows who takes part and where, `engine/script/view_ops.blood` the promises and when each step
comes. While the callback of a transition runs, the document has no frames, and a screenshot or a recording shows
the old state, as in Chromium. A transition between two documents hands `Carried` from the old page to the new one.
A transition of one element (`BoxGroup.scope`) puts its tree below that element and holds nothing else.

### What happens when a script writes style sheets?

A parsed sheet can be edited: `insertRule` parses only the new rule and puts it into the sheet's
tables. The text that scripts append to a `<style>` is read when somebody asks for a style or for the
sheet, so 300 appended pieces cost one read, not 300.

The rules of a list of sheets are filed once, in one index (`Rules`, in `engine/style/rules.blood`).
Finding the rules for an element looks at that index, and its cost doesn't grow with the number of
sheets. A new rule is added to the index. Only a change of what the others mean, such as the order of
layers, files them again. Another tree with the same list of sheets can use the same index.

Custom properties are layered. A row holds what an element changes, over a table that it shares with
its parent. When a variable changes on the root, elements whose own rules stay the same compute again
only if their style used the variable, without matching a selector.

Many elements of a page are alike. When many are styled at once, one of each kind (`kinds.blood`) is
matched, and the others only against selectors about places and states.

Style and layout start single-threaded. JavaScript forces them to be synchronous anyway, pages in
tests are small, and incremental work beats parallel work. If a profile shows a large first layout
dominating, split it by independent subtrees.

### What if a picture takes too long to draw?

Tiles are drawn apart, so a tile draws all that its pixels depend on, also what lies outside of it. One wide
blur makes that a few times the work, and a page can nest hundreds. So before its tiles, a picture adds up
(`Raster.open_drawing`) what the filters of all tiles would draw. Up to about 3 s of work nothing changes, and
the pixels are Chromium's. Beyond it, bands of 1024 rows are drawn once and the tiles copy from them, and if
that is still too much, blurs reach less far. The time limit, 30 s or `--timeout`, is looked at between
operations, and a picture that is late fails with `timeout`. What one operation costs has to be bounded where
it is drawn, because nothing can stop Skia inside of one.

## 4. Packages

A package may use only those with a smaller order. `blood check` refuses the rest, since manifests
list dependencies.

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
| 10 | `nt.affected` | `agent/affected/decide.blood` | Whether a test would only repeat its last run ([how](affected-tests.md)) |
| 11 | `nosferatab` | `app/run.blood` | Front door, lanes, command line |
| 12 | `nosferatab.program` | `program/main.blood` | The executable: real layers, and what V8 and the lanes call through C |
| 12 | `nosferatab.tests` | `tests/host_tests.blood` | Tests of the whole browser with stand-ins |

The front ends `nt.cdp` and `nt.mcp` only translate: bytes in, commands out, replies in, bytes out.
They can't name `nt.driver`; `app` connects the two. `Browser.submit` never
waits, and `Browser.turn` does one piece of work, so a page that is loading holds up no other.
A command goes behind the tasks that its page has ready when it arrives (`nt.script.line_up`), and input before
them, as in Chromium. Tests rely on it without knowing: what they ask one after the other sees a busy page some
tasks later each time.

`native/*` implements the services `Js`, `Raster`, `Shaper` and `Fetcher`, and only `app` and `program` connect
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

### Images

**What stays in memory of an image?** Its file, once for all pages that show it. Pixels are made while a
picture is drawn, at about the size drawn, and up to 32 MB of them stay for the next picture. When nothing
has drawn them for two seconds they go too, with what malloc still holds from the drawing. Each lane looks
once, two seconds after its last work, when it also collects the garbage of a heavy page (`app/rest.blood`).
So nothing keeps an idle process awake. While pictures
follow each other within two seconds, or a video is recorded, pixels that fit the 32 MB are decoded once. The price is the first
picture after a pause: on a 4-core Linux machine 118 ms instead of 10 for a page with eight photos, while
the process shrinks from 31 to 17 MB. A page without photos draws as fast as before.

A page lets go of image files that it no longer shows when it has 64 images or 8 MB of them, and then
whenever either has doubled. At rest it keeps at most 8 MB that it doesn't show.

**How does an animated GIF, WebP or PNG move when nobody draws the page between two screenshots?** Its frame
follows from the page's time alone: when it first showed, how long its frames stay, and how often it plays
(`engine/image/moving.blood`). So a look at the page works out one frame, and between looks nothing happens.
Only a recording or a live view asks when the next frame is due, and only for images in the display list.

- A frame that shows has an image id of its own. Whatever compares display lists then sees the change, such as
  the reuse of a screenshot's unchanged parts, and needs no rule for it.
- Most frames say only what differs from an earlier one. A new one is drawn over the pixels of the last if they
  are still there, else over all that lead to it. The last one's pixels go then, so one frame of a film stays.
- Chromium shows an image from the frame in which it first comes into view. Nobody looks at that moment here, so
  we take the later of two: when its file arrived, and the last look at which it wasn't there.
- `drawImage` and WebGL take the first frame, as in Chromium. Images inside of SVG files stay on it too, which
  Chromium's don't.

### Canvas

**When does `fillRect` on a canvas touch pixels?** Drawing at once costs a call into Skia for every
line of script, and a chart makes thousands of them between two pictures. Keeping all calls until
someone looks costs memory without end. So a context records its calls as a list, as Blink does, and
Skia runs the list over the canvas's bitmap when something needs the pixels: a picture of the page,
`getImageData`, `drawImage` from that canvas, or a list that grew past 8 MB.

```mermaid
flowchart LR
  js["fillRect, arc, fillText"] -->|nt.script| rec["List in nt.canvas"]
  rec -->|"draw_canvas"| bmp[Bitmap in Skia]
  bmp -->|"as an image"| list[Display list]
  bmp --> read["getImageData, toDataURL"]
```

- The bitmap keeps its state between lists, so `clip` and `save` cross from one list to the next.
- A bitmap gets a new image id each time it changes. A display list that shows it then differs by
  itself, and the cells that video compares by hash are drawn again.
- Bitmaps are in the native order of the Skia archive, R G B A on macOS and B G R A on Linux. Skia's
  older drawing code takes only that order and rounds otherwise than its raster pipeline, and
  Chromium's canvases go through the older code.
- The pixels of a large canvas wait until somebody looks at them, while its list is short and names no
  other pixels or fonts (`can_wait` in `nt_sk_canvas.cc`). Pages make patterns on canvases that they only
  turn into files, tldraw 680 MB of them for a moment. Such a file is encoded from pixels that live no longer.
- V8 hears after each task how much the bitmaps weigh (`tell_weight`). By itself it would only collect
  after some hundred MB, so `nt_v8_weigh` asks for a collection once 32 MB, or as much as the heap has,
  came since the last one. What that lets go of is closed after the task.
- `Page.draw_canvases` comes before `Page.update` for every picture. Nothing may draw on a canvas
  while a display list is replayed.
- **Why doesn't each `lineTo` cross into Blood?** The crossing costs more than the line. A member whose
  `args` start with `~` in `canvas_table.blood` answers nothing and can't fail in Blood, so
  `nt_v8.cc` checks its arguments and keeps the call. All that wait cross together, as one host call
  with the operation `WAITING_CALLS`, before any other host call and when a script returns. Order
  therefore stays as written, and anything that reads sees all that came before. V8 may call such
  members straight from compiled code. A `lineTo` takes one record of 32 bytes, which `Waited` in
  `host.blood` describes.
- **Why does a shaped word keep its ink?** `measureText` answers with the rectangle around the glyphs, and
  finding the font in Skia for it was a fourth of the call. The rectangle follows from the font and the text,
  which are the key of the word in the cache of `nt.text`. So it is kept there, and goes when the word goes.
- Charts set their font again before every label. `Styles.read_font` therefore reads the usual form,
  such as `bold 12px "Helvetica Neue", sans-serif`, in one pass, and leaves the rest to the CSS parser.
- The JavaScript half, such as `ImageData`, is `Interface.setup` in `canvas_table.blood`. It runs when a
  script first meets the interface, because running it for every page added 0.6 ms to each.
- An `OffscreenCanvas` is a row of `Objects` that owns a canvas element which no script sees, so both
  kinds of canvas share all code. After `transferControlToOffscreen` it owns the element on the page.
  Its clips have hard edges, though (`Context.hard_clips`), as in Blink.
- An `ImageBitmap` owns a bitmap number. Bitmaps are Skia's and belong to no thread, so a message to a
  worker carries the number. V8 is told how many bytes hang on wrappers (`Js.weigh`), or a script that
  drops big bitmaps would never make it collect.

**How does a worker's drawing get onto the page, when neither may touch the other?** The worker draws on
a hidden canvas of its own empty page. After each task that drew, `show_drawings` copies the bitmap, which
shares its memory until the next drawing, and puts it into the page's `Inbox`. Letters queue up there,
but pictures don't: a new one replaces one that the page has not taken, and what the page no longer shows
goes back the same way for the worker to free. So a worker that draws faster than the page looks costs
three bitmaps and not hundreds.

`filter` takes the functions of CSS. Page painting draws those as the compositor does, but Blink draws them
in a canvas through its SVG effects, which round otherwise. So both read the same parsed value, and
`nt.paint.canvas_filter` writes words of its own for the canvas.

Not there yet, and in the ledger when a page uses them: `url()` in `filter`, WebP output, and font
properties other than spacing and `fontVariantCaps`.

### WebGL

**Chromium has a process and a graphics driver for WebGL. What do we need, without a GPU?** The same two layers
that Chromium uses when it has none either: ANGLE turns OpenGL into Vulkan and checks calls as WebGL asks for,
and SwiftShader is a Vulkan driver that compiles shaders for the CPU. Both come from the commits of the pinned
Chromium and with its settings (`native/deps/gl`), because they decide each pixel, as Skia does elsewhere.

They take 11 MB on Linux and more on a Mac, and most pages never ask for them. So nothing of them runs before the first
context, not even their constructors, and a page without WebGL pays only for the disk. They are a part of the program:
macOS trusts the program's signature with the Keychain, and could not vouch for a library beside it.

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

- **Why a buffer?** A map makes many hundred calls for a frame, and most answer nothing. A call that does answer, such as
  `readPixels`, empties the buffer and waits. Everything else goes on while the other thread draws. What JavaScript
  already knows, such as the bound texture, it answers alone.
- **Why words and no pointers?** The words are the only way in. Names, sizes and ranges are checked behind them, so
  the reading side can move to a process of its own one day without a change to the JavaScript side. That is how
  Chromium's command buffer works. Today it runs in the page's process, inside the sandbox, so a flaw in ANGLE or
  SwiftShader is a flaw of that process. `--no-webgl` closes this way for pages that one doesn't trust.
- **Why one interface for both versions?** `WebGL2RenderingContext` has all calls of version 1, with a few more rules.
  `tools/gen-webgl.py` writes the calls that only pass numbers on, for both sides, from Khronos' interface files.
- **Limits.** 16 contexts for a page, after which the oldest is lost, as in Chromium. 2 GB of memory for all contexts,
  which ANGLE and SwiftShader count themselves (`native/deps/gl/rest.cc`), 256 MB of waiting calls, 4 MB for a shader.
  Draws only queue their work, so the thread waits for it from time to time (`Context::pause`), sooner when it is
  slow. A list that isn't done after 50 s then costs its context only, not the WebGL of other pages.
  A call that takes 30 s, or a list of calls that takes 60 s, ends WebGL for the process, since nobody can stop
  compiled shader code halfway. It isn't less, since a call that reads pixels waits for the code of all shaders before it.
  Machine code isn't counted: about 2.7 MB for a shader of 400 lines, and the last 1,000 or so are kept.
  SwiftShader keeps the source of every shader until its device ends, so when the last context closes and more than
  24 MB stay, the device ends too. A new one takes about 5 ms.
- **A system without its object?** `native/deps/lock.txt` names one for each system, built and compared with Chromium by
  the `gl` workflow. Where it has none, `native/deps/gl/none.cc` stands in, and pages get no context.

### Documents that arrive slowly

**A server renders a page in steps and sends each as it is ready. When do its scripts run?** As in Chromium,
as soon as they are here. A navigation asks for its answer in pieces (`Ask.stream`), and the session gives them
when it is certain that they are HTML and no driver may replace them.

- `nt.page.arrived` sorts what came so far. When all of it is here, which is the usual case, nothing differs
  from a document that came whole.
- Otherwise the page begins with the parser left open (`Page.expect_rest`). It takes the rest from the network
  by itself, between tasks, so timers and frames run in the gaps.
- A script that writes in such a gap starts a new document, and one that calls `stop()` ends the old one.
- If the connection breaks, the document stays "loading" for ever (`Progress.Cut`), as it does in Chromium.

### Markup from scripts

**What stands between a script's string and the tree?** `setHTML` must drop scripts and handlers,
`setHTMLUnsafe` must not, and a stream gets its markup in pieces. All three are one parser with a
`nt.html.Treatment`: which sanitizer applies, if any, and whether scripts may run.

- The sanitizer works while the tree is built, or on the finished fragment, never on text. What it drops
  is therefore never in the page, so no picture loads and no custom element is upgraded.
- `Page.open_stream` keeps such a parser between two writes. Each step hands back a `StreamStep`, because
  a script in the markup runs between two steps, when nobody holds the page.
- The JavaScript half is a part that a page gets when it first uses it (`engine/script/parts.blood`).
- **Trusted types** are asked for by `Page.requires_trust`, from the header or a `<meta>`. A member's letters
  `m` and `M` in the tables mean what `S` and `E` do, and also hand over the object itself, so that Blood can
  tell a `TrustedHTML` from a string that reads the same. `Js.code` tells V8 what a `TrustedScript` holds.

### Device pixels

**At a device pixel ratio of 2, where does a 0.5 px border go?** Two answers are possible. Style can
multiply every length by the ratio, so that boxes snap to real pixels and the border is one pixel
wide. Or layout can work in CSS px and only the raster scales by 2, so that boxes snap to whole CSS px
and the border is two pixels wide.

Chromium does both. A window on a real 2x display multiplies first. Under
`Emulation.setDeviceMetricsOverride`, which Playwright and Puppeteer use for `deviceScaleFactor`, it
lays out in CSS px and scales the raster. Our references are made that way.

So every length from style to the display list is in CSS px, and `raster_page` takes the ratio as its
scale. Besides the raster, the ratio matters only to media queries, `devicePixelRatio` and the choice
of an image from `srcset`. A change of ratio alone needs no new layout. We don't match a Chromium
started with `--force-device-scale-factor` or run on a real 2x display, where fractional sizes snap
differently.

**Out-of-flow boxes come last.** An absolutely positioned box can't move anything in flow, but it needs
the finished size of its containing block. So layout of the flow only leaves a placeholder at its
static position (`Work.put_positioned`), and one walk afterwards sizes and places each box
(`engine/layout/positioned.blood`). Its fragment is a child of its containing block, after the other
children. `Fragment.order` keeps the document order that painting needs, with `Tree.ranks` where an
anonymous block has changed it.

**CSS anchors are found on the same walk** (`engine/layout/anchored.blood`; `engine/page/anchor.blood` is
about scroll anchoring, which is something else). By the time that a box is placed, the walk has passed
all that Blink lets it be anchored to, so it notes where anchors are and which scroll containers, sticky
boxes and transforms are around them. The style of an anchored box holds its anchor functions
unevaluated, and one more style for each `position-try-fallbacks`; layout evaluates them and tries the
styles one after the other. The box goes to where its anchor shows now, so scrolling an anchor needs a new layout
(`Tree.follows_anchors`), in which only anchored boxes are laid out again. Blink moves the box by a
translation instead and lays it out later. A page without `position-anchor`, `position-area` or an anchor
function skips all of it after one check of `Styles.anchor_use`.

**What a table says beside its fragments.** The fragment of a table covers its captions too. When it has
captions, columns or collapsed borders, `Fragment.text` points into `Tree.tables`: where the grid is,
which columns have a background and where, and one entry per edge of the grid with the style whose border
won. That is why a cell, row or section in a table with collapsed borders has a style of its own in the
tree: its borders have the widths that layout used and no color, so painting draws only the edges.
`HIDDEN` in `Fragment.edges` marks rows and cells that `visibility: collapse` took out. They keep their
place in the tree, because scripts can still ask for their rectangle. `position-visibility` hides boxes
the same way.

**Columns are laid out as one long strip.** Blink lays out one column after another and hands a break
token from each to the next. Here the content of a row of columns is laid out once in a strip that is as
wide as a column, and every column is a stretch of it (`Work.strip`). Where something may not be cut, the
rest starts at the next column's top. Only at the end does `slice.blood` turn the strip into one piece per
column, side by side. A box that is in more than one column then has a fragment for each, with
`CONTINUES` in `edges` where the box goes on, as inline boxes in several lines have. The height of
balanced columns is a search: a first pass without an end tells how tall the content is, further passes
stretch the columns until everything fits. Those take boxes from the first pass as they are when no
column ends inside of them (`reuse.blood`), so three columns cost hardly more than one.

**What has rows is cut afterwards.** The content of a flex container, a grid or a table is first laid out in
one piece. If a column ends inside of it, `pages.blood` goes through its rows and moves down what may not
stay, back to the last good place if a break would fall on a bad one. An item or a cell with the end of a
column in it is laid out again where it is (`relay`), as part of the strip. Columns inside of columns know
where the outer ones end and make a row of their own for each. Absolutely positioned boxes wait until the
columns around their containing block are done and are then cut themselves (`positioned.blood`). The
search for the height still counts them: each pass lays them out where they would go and asks how tall they are
and what they lack (`demand_of_positioned`), as a column that is too low for them has to grow in Chromium.

`Tree.column_rules` has one rectangle for each line between two columns (`column-rule`), sorted by the
fragment of the container. They can't come from the fragments, since an empty column still has a line.

**Vertical text is laid out as if it were horizontal.** Blink's algorithms ask for inline and block
sizes everywhere. Ours know one direction: `x` runs along the lines, `y` from one line to the next. So
before layout, `turn_boxes` (`engine/layout/turned/turn.blood`) gives each box in vertical text a style
whose sides, sizes and overflow have traded places (`engine/style/turn.blood`), and when `flatten` writes
the fragments, `to_page` turns each rectangle back. Fragments are always in the page's directions, so
what reads boxes later needs no second case. Only what is about lines or the start of scrolling asks for
the writing mode. A page without vertical text pays for one look
at its styles, and the lists below stay empty.

- **Two directions per box.** `Boxes.faces` says how a box itself is seen, which is how the block around
  it is written, and `Boxes.frames` how its content is.
- **Two rows where they differ.** The outer row (`TURNED`) looks to its parent like any box and only lays
  out the inner one, its core, which holds the content. If one is vertical and the other isn't (`ACROSS`),
  the space given to the core has width and height swapped. In the tree both are one fragment again.
- **Paint reads the page's own styles.** Layout sees `BoxNode.style`, which is turned. The fragments get
  the style from `Boxes.upright`. `Boxes.on_first` holds turned styles for `::first-line`.
- **Lines have a central baseline** in `vertical-rl` and `vertical-lr`, unless `text-orientation` is
  `sideways` (`centered` and `centered_font` in `inline/line.blood`). Paint turns
  the text with the page.
- **Upright letters** are a matter of the font set (`nt.text.Orientation`), as in Blink, so shaped words
  are kept apart by it. Text is split where the letters begin to stand (`orientation_run`), and such a run
  (`Run.upright`) is shaped from top to bottom with the font's vertical metrics, or its height if it has
  none. Paint turns these letters back.

When something changes on such a page, results are reused as always, but the tree is written anew
instead of patched.

**Scrolling needs no layout.** Layout ends with a list of scroll containers and how far each can move
(`engine/layout/scroll.blood`). Scrolling one moves the fragments right below it, so painting, hit
testing and geometry read final positions and know nothing of offsets. The viewport is the exception:
its content stays at its place in the document and the window moves over it, because a full page
picture and a scrolled one are then the same drawing. Fixed boxes move along with the window. Sticky
boxes are placed again after each scroll. A container that snaps is the one thing that waits for a frame:
each frame measures its snap areas again (`engine/page/snap.blood`), and scrolls until the next one use
those.

A layout can move what a scrolled container shows. Just before it, the page picks an anchor in the old
boxes, and after it scrolls by as much as the anchor moved (`engine/page/anchor.blood`). Pages that are
not scrolled down pay nothing for this.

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

**Attributes are columns too.** An element with attributes has one 32-byte row in `Doc.elements`. Its attributes
lie side by side in a second column, 12 bytes each, and their values in one text (`engine/dom/attrs.blood`). So a
new element needs no allocation, and 100,000 elements with four attributes take 20 MB where they took 36.
A value that is replaced leaves waste, which goes once it is more than half.

**JavaScript reads these columns in place.** With each answer to a DOM call, the engine lends its nodes, elements,
attributes and values, and the nodes of a list that the call was about. Until the script calls the engine again
or ends, nothing can change them, so C++ answers `nextSibling`, `className`, `getAttribute` or `list[i]` alone.
A member with a letter at `nt.script.Member` can do so. Names of tags and values of `class` are atoms, and
an atom never gets another text. So C++ keeps one JavaScript string for each atom that a script has read, and drops
them all with the page. Other values become a new string each time.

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
- A node that a script puts into a document of another page (`engine/script/strangers.blood`) can't keep
  its number. `Page.pack` describes the tree as text and places in a list, `Page.unpack` builds it there, and
  `Js.tree_moved` lets the wrappers name the new nodes, so scripts of both pages keep their objects.
  Listeners, control values and shadow trees move too. A custom element keeps its class through
  `Page.brought`, which names the page that defined it. `Js.home` tells whose an object is.
- Events and ranges move alike with `Js.object_moved`. An observer of another page's nodes has a stand-in
  there that tells it.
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
| Pixels of images | Skia's side keeps the files, and decodes while it draws, at about the size drawn. Up to 32 MB of pixels stay for the next drawing |
| Images with `loading=lazy` | They wait until they are less than 1250 px from what the window and the scroll containers show, as in the full Chrome. (`chrome-headless-shell`, which Playwright starts by default, takes 3000.) A frame looks for them only after a layout or a scroll (`engine/page/lazy.blood`). A picture of the full page does not load them, in either browser |
| TLS and HTTP | macOS's own libcurl with the system's trust store, loaded by the first request so that a page from a file pays nothing. It follows no redirects and keeps no cookies: `nt.net` does, because interception and the request log need every step. Blood's TLS is unaudited, so page traffic never uses it |
| `crypto.subtle` | BoringSSL at the commit that the pinned Chromium uses, behind `nt.script.Ciphers` (`native/crypto`): RSA, elliptic curves and AES. Keys cross as PKCS8 or SPKI bytes, so the C++ side keeps nothing. Digests, HMAC, HKDF and PBKDF2 are Blood's |
| Memory | Whoever allocates frees. Buffers are lent for one call |
| Unsafe | `std.Unsafe` only in `native/*`, C and C++ only there too |
| Assembly | None now. Five routines were measured on the M1, and none made a whole step faster. One that does goes in `native/`, and the next section says what stands beside it |

**Where assembly may pay:** scanning HTML and CSS bytes, comparing images, PNG filters, and pixel
format conversion. Try Blood's `std.simd` first. V8 and Skia already carry their own.

### What if the next machine isn't a Mac?

Today we ship for one machine, an arm64 Mac, and tune only for it. Other chips and systems come later.
How do we use everything the M1 has, without having to take the engine apart then?

The expensive part of a port is never the assembly. It is the assumption nobody wrote down: a loop that
needs a cache line of 128 bytes, or a folder name in the middle of the layout code. So we don't write
less for the Mac. We keep it where one can find it:

```mermaid
flowchart TB
  E["engine, agent: pure Blood, no system and no chip"] --> S["a small service or C header"]
  S --> F["the fast one: VideoToolbox, arm64 assembly"]
  S --> P["the portable one: Blood or plain C"]
  T["one test"] -. "same input, same result" .-> F
  T -.-> P
```

The portable version has three uses, which is why it isn't wasted work. It says what is correct, it lets
Linux test everything above it, and it is the first version on the next machine.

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

**The machine is chosen when we build**, by `Link` in `package.blood`, `@target(os: ...)`,
`std.os.target()`, or `#if` in C, since Blood tells systems apart but not chips. So the M1 pays nothing: no
table of functions, no question in a loop. The price is one build for each kind of machine. If one build
must ever serve chips with different instructions, as x86-64 may need, choose once at the start, and per
call of a whole buffer.

Three things look like machine details and need care:

- **What pages can see.** The user agent, default fonts and the weight of text are the Mac's on every
  machine today, because Chromium on the Mac is the reference. On another system Chromium itself looks
  different. So these belong in tables with one column for each system, not in conditions.
- **Floating point.** An arm64 compiler likes to join a product and a sum into one step, which rounds
  once instead of twice. `native/deps/build.sh` switches that off for C++, since one bit can move a pixel.
- **What we do rely on.** 64-bit addresses, little-endian numbers and threads. The page size, the size of
  a cache line and unused bits of addresses are not on this list.

## 7. Correctness

Order of authority: the pinned Chromium, then the standard, then our taste.

1. **Port, don't invent.** Layout and paint follow the Blink files named in the comments of each package, with
   `LayoutUnit` arithmetic and the same rounding at the same points. Two correct layouts that round
   differently are one pixel apart, and one pixel is a failed comparison.
2. **Compare structure before pixels.** The harness checks computed styles, then boxes, then pixels.
   The first level that differs is where the bug is.
3. **A tolerance is a debt.** Each one names its reason in the harness.

## 8. Safety

Pages under test are mostly the user's own, but they load third-party code, so treat them as hostile.

- On macOS the process runs in a sandbox, and passwords stay in a second process that no page code reaches.
  [Sign-ins](sign-ins.md) has the design and what is built.
- Page-derived keys use `std.SecureMap`. Nesting, node counts and list lengths have limits.
- Arithmetic on page data saturates (`Lu`) or wraps on purpose. An overflow trap ends the context.
- A page can replace every function that our JavaScript calls, so what it may not know never gets there.
  The real head and body of an answer from another site stay in `engine/script/truths.blood`. A `Response`
  has only a number for them, which the Cache API and service workers hand back. For the same reason each
  operation checks by itself whose cache, registration or request a number means.
- V8 is built with pointer compression and its own sandbox, as in Chromium (`native/deps/v8`). The process
  boundary is still the only strong defense, and all contexts of a browser share one process. So contexts that
  must not trust each other need browsers of their own.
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
6. **Would I have to look for this on another machine?** If it is only true on a Mac, it belongs behind
   an interface in `native/`, with a portable version beside it.
