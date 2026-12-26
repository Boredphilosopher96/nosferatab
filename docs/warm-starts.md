# Starting tests from a warm app

A design, and nothing of it is built. It says what would have to be copied, which ways there are, and which
two experiments decide.

## 1. The problem

**Forty tests, and each one opens the app, signs in, waits for the dashboard, and then checks one thing. Why
does every test repeat the same first ten seconds?**

Because a test must not see what another one did. The usual way to be sure of that is to begin from nothing.
What we want is to begin from the same *something*: the app after boot and sign-in, as often as we like,
where no test can change what the next one gets.

How much is there to win? In our stand-in for a heavy dashboard (5,000 rows, Linux) a page load takes about
180 ms once its scripts are compiled, and a whole test about 350 ms with one worker. So a warm start could
save up to half there. An app that signs in through three redirects and then fetches its data for seconds
would gain far more. The gain is the app's boot time, so it has to be measured on the real app first.

## 2. How others got here

| Step | What is kept | What each test still pays |
| --- | --- | --- |
| Begin from nothing | Nothing | Everything |
| Playwright's `storageState` | Cookies and localStorage after sign-in | Loading, compiling, booting, fetching |
| [Compiled scripts](compiled-scripts.md) | V8's bytecode too | Booting and fetching |
| Answers from a recording | The app's responses too | Booting |
| **Warm app** | The running page | Copying it |

The first four keep *inputs* and run the app again, so whatever they get wrong shows up as a slower or a
failing boot. The last one keeps the *result*. That is why it is the fastest, and why its mistakes are worse:
the app runs on in a state that no user could ever reach.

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
| JS heap | Every object, closure and half-finished `async` function | V8 has no copy for that (section 4) |
| DOM, styles, layout | Plain memory in Blood's vectors | Easy alone. Node numbers must stay the same, since wrappers hold them |
| Compiled code | Leave it out, or copy memory pages | Without it, the first steps are slow again |
| Timers, animation frames | Deadlines, relative to page time | An app that notices a jump of its clock may sign out |
| Open requests, WebSockets, event streams | Can't be: the server knows one other end | Wait until there are none, or close them and let the app reconnect |
| Workers | A heap and a thread each | A second consistent copy at the same moment |
| localStorage, IndexedDB, cookies | Copy, and never write back into the original | Simple, as contexts already have their own |
| The server's data | Can't be | Tests that change it collide, as they do today |
| Random numbers | A new seed for each copy | Two copies would create the same "unique" ids |

## 4. The ways to do it

### A. V8's snapshot

V8 can write a context's heap into a blob and start from that. Node and Chromium start this way. It is made
for a heap that has been *prepared*, not for one in use:

- It needs an isolate that was created for this, with every native function in a table by address.
- No JavaScript may be running and no microtask may wait. Exported WebAssembly functions end the process.
- Each wrapper of a DOM node, and every other tie to the engine, needs code of ours that writes and restores
  it. We have hundreds of interfaces, and global handles aren't written at all.
- Bytecode may stay, machine code and what V8 learned about types go.

Good for one thing: a world with our own interfaces already in it, before any page's script. That is worth
about as much as creating a world costs, which is another project.

### B. Our own copy of the heap

Structured clone copies data, but no closures and no functions. A React app *is* closures. There is no
interface of V8 for this, so it would mean a fork of V8. No.

### C. `fork()`

Let the system copy everything. The warm page sits in a process of its own that does nothing else. For each
test that process forks. The child has the same memory at the same addresses, and a page of memory is only
really copied when one of them writes to it.

```
 driver ── front door ──┬── template: boots the app once, then stands still
                        │      ├─ fork ─ test 1 (own sockets, own seed) ─ ends
                        │      ├─ fork ─ test 2
                        │      └─ fork ─ test 3
                        └── ordinary lanes, as today
```

Nothing has to be taken apart, so closures, half-finished `async` functions and layout just work, machine code
too. What fails is what the kernel does *not* copy:

- **Threads.** Only the thread that called `fork` lives on. V8's helpers, libcurl's thread, the raster pool
  and the watchdog are gone, and a lock that one of them held stays locked for ever. So the template must
  stop all of them first, and the child must start them again. We own three of them. V8's default platform
  isn't made for that, so we would need our own.
- **macOS.** Apple allows little more than `exec` after `fork` in a program that uses its frameworks. CoreText,
  Security, VideoToolbox and libdispatch are such ones, and some of them end the child on purpose.
  Chromium forks ready processes on Linux only. The template would have to stay away from the frameworks
  altogether, or have all fonts ready before the fork.
- **Memory for machine code.** From the source of macOS's kernel (`vm_map_fork` and
  `vm_map_entry_copy_code_signing` in xnu) the child keeps it, writable and executable as before. We haven't tried
  it.
- **Garbage collection.** A full collection writes marks all over the heap. In the child that copies pages
  one by one, so a test's first big collection costs time and memory. Collecting just before the fork helps.

### D. Keep the page, and undo

One process, and after each test everything written is put back. That needs a note of every write, or the
memory protection that `fork` already has. It gains nothing over C but one address space, and a test that
crashes takes the template along. No.

## 5. What would go wrong for a tester

A warm start must never make a test pass that would fail from a cold one. These are the cases to design for:

1. **The app isn't quiet.** A request is still open at the moment of the copy. Rule: the point is only taken
   when no request, no worker and no socket is open. Otherwise it is refused, and the answer names what is open.
2. **The session is shared.** All copies have the same access token. Once one of them signs out or renews it, the
   server may refuse the others. `storageState` has this problem already, so it is known to testers.
3. **The clock.** A copy that is made ten minutes later has an app that believes it is ten minutes ago. Page
   time must go on from where it stopped, and then `Date` differs from the server's. Or it jumps, and timers fire at once.
4. **The app changed.** The template belongs to one build. It lives only as long as the browser process that
   made it, and never in a file, so it can't be older than the run.
5. **Hidden order.** What the boot did is no longer tested by every test. So a run should start one test
   cold, to notice an app that no longer boots.

## 6. What a test would look like

```js
// Once for each worker
const warm = await nosferatab.keep(page)      // refused with a reason while requests are open
// For each test
const page = await warm.open()                // a copy, in a process of its own
```

For Playwright it would be a fixture that we ship. A test that doesn't use it runs as today. A copy lives in
its own process, so a crash ends one test only. It costs what `process` costs in
[architecture.md](architecture.md), less all memory that stays shared.

## 7. What to do

Do the cheap steps first, and measure after each on the real app:

1. Compiled scripts, which are done (#255), with `storageState`.
2. **Measure where the boot goes.** If it is mostly waiting for the server, answers from a recording give
   nearly the same gain. Playwright's `routeFromHAR` does that today, and it is safe. Only if it
   is mostly the app's own JavaScript does a warm app pay.
3. **One small experiment for C, on a Mac:** a program with our V8 library, no frameworks and no helper
   threads. It warms up a function until it is machine code, forks, and lets the child run it, compile more
   and collect garbage. If that isn't stable 10,000 times in a row, C is dead on the Mac, and so is this design.
4. Only then the template, first without fonts, pictures or video in the child, to see what else breaks.

My expectation is that step 2 ends it: most of a sign-in is waiting, and a recording removes waiting
without copying a single object.

**How to think about it.** There are two ways to make a repeated start cheap: keep the inputs and make the
work faster, or keep the result and copy it. Keeping inputs can only cost time when it goes wrong. Keeping
results can cost the truth. So take the first as far as it goes, and take the second only for the part that
is still too slow and whose borders you can count.
