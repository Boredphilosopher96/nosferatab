# Starting tests from a warm app

A design; nothing is built. Should each test start from an app that is already booted and signed in? This says what would
have to be copied, the ways to do it, and the two experiments that decide.

## 1. The problem

Forty tests each open the app, sign in, wait for the dashboard, then check one thing. They repeat that because a test must
not see what another did. We want each to begin from the same *something*: the app after boot and sign-in, which no test
can change for the next.

On our heavy dashboard stand-in (5,000 rows, Linux) a load takes about 180 ms once scripts are compiled, a whole test
about 350 ms with one worker, so up to half could go. An app with three sign-in redirects and seconds of data fetching
gains far more. The gain is the app's boot time, so measure that on the real app first.

## 2. What each step keeps

| Step | Kept | Each test still pays |
| --- | --- | --- |
| Begin from nothing | Nothing | Everything |
| Playwright's `storageState` | Cookies and localStorage after sign-in | Loading, compiling, booting, fetching |
| [Compiled scripts](compiled-scripts.md) | V8's bytecode too | Booting and fetching |
| Answers from a recording | The app's responses too | Booting |
| **Warm app** | The running page | Copying it |

The first four keep *inputs* and run the app again, so their errors show as a slower or failing boot. The warm app keeps the
*result*: fastest, but its errors are worse, since the app runs on in a state no user could reach.

## 3. What a running page is

```
           ┌────────────── one page ──────────────┐
 inside    │ JS heap ── wrappers ── DOM           │  copied together or not at all,
 the       │    │                    │            │  because they point at each other
 process   │ timers, promises     styles, layout  │
           │ observers            canvases, images│
           │ workers (threads of their own)       │
           └────┬──────────┬──────────┬───────────┘
 at the         │          │          │
 border    sockets     storage     clock, random numbers
                │          │
 outside   the server    a profile's files      ← nobody can copy the server
```

| Part | To copy it | Trouble |
| --- | --- | --- |
| JS heap | Every object, closure and suspended `async` function | V8 can't copy that (section 4) |
| DOM, styles, layout | Plain memory in Blood's vectors | Easy alone; node numbers must stay, since wrappers hold them |
| Compiled code | Skip it, or copy memory pages | Without it, the first steps are slow again |
| Timers, animation frames | Deadlines relative to page time | An app that notices its clock jump may sign out |
| Open requests, WebSockets, event streams | Impossible: the server knows one other end | Wait until none are open, or close them and let the app reconnect |
| Workers | A heap and a thread each | A second consistent copy at the same instant |
| localStorage, IndexedDB, cookies | Copy, never write back to the original | Simple; contexts already have their own |
| The server's data | Impossible | Tests that change it collide, as today |
| Random numbers | New seed per copy | Otherwise copies create the same "unique" ids |

## 4. The ways to do it

**A. V8's snapshot. No.** It writes a *prepared* heap, not one in use: it needs an isolate created for it with every
native function tabled by address; no running JavaScript or pending microtask; exported WebAssembly functions end the
process; every DOM wrapper and engine tie needs our own serialization code, across hundreds of interfaces, and global
handles aren't written at all; machine code and type feedback are dropped. Useful only for a world with our interfaces
preinstalled, before any page script, which is a separate project worth about one world creation.

**B. Our own heap copy. No.** Structured clone copies data, not closures, and a React app *is* closures. V8 has no API for
it, so it means forking V8.

**C. `fork()`. The only candidate.** The warm page sits in its own idle process, which forks per test. The child has the
same memory at the same addresses, copied only on write.

```
 driver ── front door ──┬── template: boots the app once, then stands still
                        │      ├─ fork ─ test 1 (own sockets, own seed) ─ ends
                        │      ├─ fork ─ test 2
                        │      └─ fork ─ test 3
                        └── ordinary lanes, as today
```

Closures, suspended `async` functions, layout and machine code just work. What breaks is what the kernel doesn't copy:

- **Threads.** Only the forking thread survives. V8's helpers, libcurl's thread, the raster pool and the watchdog vanish,
  and a lock one of them held stays locked. The template must stop them all first and the child restart them. We own
  three; V8's default platform isn't built for this, so we'd need our own.
- **macOS.** Apple allows little beyond `exec` after `fork` in a program using its frameworks (CoreText, Security,
  VideoToolbox, libdispatch), and some kill the child on purpose. Chromium forks ready processes on Linux only. The template
  would have to avoid the frameworks entirely, or have all fonts ready before forking.
- **Executable memory.** Per xnu's source (`vm_map_fork`, `vm_map_entry_copy_code_signing`) the child keeps machine code
  writable and executable as before. Untried.
- **Garbage collection.** A full collection writes marks across the heap, copying pages one by one in the child, so a test's
  first big collection costs time and memory. Collecting right before the fork helps.

**D. Keep one page and undo writes. No.** It needs a log of every write, or the memory protection `fork` already has. It
gains only one address space over C, and a crashing test takes the template with it.

## 5. What would go wrong for a tester

A warm start must never make a test pass that would fail cold.

1. **The app isn't quiet.** A request is open at the copy. Rule: refuse while any request, worker or socket is open, and name it.
2. **Shared session.** All copies hold the same token; once one signs out or renews it, the server may refuse the others.
   `storageState` already has this, so testers know it.
3. **The clock.** A copy made ten minutes later has an app that thinks it is ten minutes ago. Either page time continues
   and `Date` disagrees with the server, or it jumps and timers fire at once.
4. **The app changed.** A template belongs to one build. It lives only as long as the browser process that made it, never
   in a file, so it can't outlive the run.
5. **Hidden order.** The boot is no longer tested by every test, so a run should start one test cold.

## 6. What a test would look like

```js
// Once for each worker
const warm = await nosferatab.keep(page)      // refused with a reason while requests are open
// For each test
const page = await warm.open()                // a copy, in a process of its own
```

A Playwright fixture we would ship; tests without it run as today. Each copy is its own process, so a crash ends one test.
It costs what `process` costs in [architecture.md](architecture.md), minus memory that stays shared.

## 7. What to do

Cheap steps first, measuring each on the real app:

1. Compiled scripts (done, #255) with `storageState`.
2. **Measure where the boot goes.** If mostly waiting on the server, recorded answers give nearly the same gain, safely,
   with Playwright's `routeFromHAR` today. A warm app pays only if the boot is mostly the app's own JavaScript.
3. **One experiment for C on a Mac:** a program with our V8 library, no frameworks, no helper threads, warms a function to
   machine code, forks, and has the child run it, compile more and collect garbage. Not stable 10,000 times in a row: C is
   dead on the Mac, and with it this design.
4. Only then the template, first without fonts, pictures or video in the child.

Expectation: step 2 ends it. Most of a sign-in is waiting, and a recording removes waiting without copying an object.

Keeping inputs and making the work faster can only cost time when it goes wrong; keeping results and copying them can cost
the truth. Take the first as far as it goes, and the second only for what is still too slow and whose borders you can count.
