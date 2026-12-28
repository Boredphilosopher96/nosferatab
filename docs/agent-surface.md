# Agent surface

What each way in offers, what each tool answers, and where they stop.

An agent that sees a button 2 px too low gets, from a screenshot, thousands of tokens and no cause. Every answer here aims
to say *what* differs, *where* in the document, and *which line of CSS* did it. Four rules follow from that:

1. **Small by default.** Text first, pictures on request, `since` to get only news.
2. **No sleeping.** The engine knows when nothing is left to do, so a wait is a condition, never a duration.
3. **Repeatable.** Virtual time, a fixed random seed and fixed fonts are the default for tests.
4. **Errors say what to do.** `covered: #save is under div.modal, close it or click there`.

## Ways in

All four translate to the same `nt.proto.Command`.

| Front end | For | Package |
|---|---|---|
| `nosferatab mcp` | Agents, over stdio | `nt.mcp` |
| `nosferatab serve --port 9222` | Playwright and Puppeteer, over CDP | `nt.cdp` |
| `nosferatab serve --allow-origin devtools://devtools` | Also Chrome's DevTools ([below](#chrome-devtools)) | `nt.cdp` |
| `nosferatab <command>` | Scripts and CI | `app` |

## Commands for agents

Register `nosferatab mcp` as a stdio server: `claude mcp add nosferatab -- /path/to/nosferatab mcp`.

A script running 15 s without a pause is stopped (`script_stopped`); `--script-limit MS` changes that, 0 turns it off.
Under Playwright and `serve` scripts run as long as they want, as in Chromium.

| Tool | Answer |
|---|---|
| `open` | Title, address, an outline of the page, and what went wrong: status, console errors, failed requests |
| `act` | Clicks, hovers, drags, fills, key presses, scrolls and waits, several per call. Waits until each target is usable, as Playwright does, then until the page has reacted. Answers what changed |
| `snapshot` | The accessibility tree as an indented outline with references such as `e12`, of the page or one element, or only what `find` matches, e.g. a heading with its section |
| `screenshot` | A PNG of the viewport, page or one element, with any rendering gaps |
| `style` | Computed values, each with the winning rule's file and line and the rules it beat. On a React page also the component |
| `layout` | Box model, position, the rules that moved it, what clips or covers it, why it has this size. On a React page also [the component](#which-file-should-it-edit), its file, and why it last rendered |
| `check` | What is wrong at 390 px and at the page's width, light and dark: sideways scrolling, cut text, low contrast, missing names. `widths` adds others. [More](#what-did-the-change-break) |
| `diff` | Against a baseline: changed regions, the elements in them, the style values that changed |
| `logs`, `requests` | Console, exceptions with stacks, network with timing. Filtered, only what is new. Web worker lines carry its URL |
| `perf` | The one or two costliest causes, each with its script line and what to do, in 25 to 100 tokens. With `profile`: functions by time and memory (top five listed, times since the profile began), the largest content and what jumped, how far and why; asking again repeats the same profile. `detail` gives everything: time by stage, all forced layouts, long tasks, heap, garbage collection, profile (up to about 550 tokens). On a React page a profile also counts re-renders |
| `video` | An MP4, plus one picture of up to nine key moments with times, since an agent can read that and not a video. With `baseline`: when and where the recording first differs from an earlier one, with that part of both as one small picture |
| `evaluate` | Runs JavaScript in the page, awaits it, answers JSON. `frame` names an `iframe`, or anything in it, to run there |
| `session` | Takes a login from another browser: headers, cookies, `localStorage`. [More](#using-a-login-from-another-browser) |
| `mock` | Answers, fails or holds requests in place of the server. [More](#without-the-server) |
| `test` | What was done since `open`, as a Playwright test. [More](#the-session-becomes-a-test) |
| `state` | Saves where the page is, and returns there. [More](#back-to-a-saved-state) |
| `run` | Several of these in one call, in order, up to the first failure |
| `sign_in` | Only with `--secrets`. Signs in with a stored secret; answers where that led, with an outline if the page still asks something. Design: [Sign-ins](sign-ins.md) |

### The outline

`snapshot` drops meaningless wrappers, doesn't repeat a name as text, and tells only states that matter. Roles, names and
states are Chromium's, so `button "Pay"` is what Playwright's `getByRole('button', { name: 'Pay' })` finds.
`nt.inspect.outline` writes it:

```text
form "Payment" e27
  textbox "Email" e32 value="a@b" required
  combobox "Country" e43 value="Sweden" options=["Norway", *"Sweden"]
  button "Pay" e58 disabled
paragraph e61: No account yet? | link "Join" e63 url=/join
```

**Frames.** An `iframe`'s content stands indented below it, whatever its origin. Its references start with the document's
number, as `f2e12`, and work wherever `e12` does. Once the frame shows another document, the reference is refused.
Selectors look into frames when nothing on the page itself matches. `act` scrolls every enclosing document and reports
`covered` when something on any of them is in front. `logs` covers all documents; `evaluate` runs in the page or in the
document `frame` names (`#pay iframe`, or `f2`); `perf` sums page and frames; `diff` names changes inside frames.

### What it costs an agent

An agent pays for every word it reads and waits for every call.

- **Nothing is said twice.** `act` answers only new or changed lines, plus references now gone. When most of the page is
  new, such as another view of an app, it answers like `open`. Rendering gaps come with pictures, not with `open`.
- **No call only to look or wait.** `open` includes the outline. `act` runs the page for up to half a second of page
  time, which costs no real time when nothing is due, and waits up to 3 s for requests running by then. A request that
  never ends is waited for once.
- **Long pages stay short.** A table row is one line, even when a grid keeps pinned columns elsewhere; a grid says how
  many of its columns are in the page. Over 4 KB with `open` or 10 KB with `snapshot`, alike siblings fold after the fifth
  and the rest is cut. `find` reaches all of it.
- **Pictures are the dearest answer.** A 1280x720 viewport costs about 1,200 tokens, ten times `layout`. So a shown picture
  is drawn at about 800x450, where text stays legible; `detail` gets full size. `layout` also says how an element is out
  of line with the sibling beside or above it.
- **A target can be what the page says.** `text=Last 7 days` finds the element with that text or accessible name, so an
  agent opens a menu and picks from it in one `act`. Exact beats case-insensitive beats partial; controls beat plain
  text; an open menu or dialog beats what it covers. Several left: the answer names them with references. Non-control
  text and partial matches are taken only after 100 ms of page time, in which something better can appear.
  Playwright's `role=tab[name="Items"]` works too, and `role=searchbox` when the page shows only one.
- **What isn't in the document can still be reached.** A virtual table holds only visible rows: `act` with `scroll` and
  `text` scrolls until the text shows, in one call, and answers that row and its two neighbors. A canvas chart is pixels,
  but its texts are drawn through this engine, so the outline lists them with positions:
  `drawn at y=516: 01-01 x=308 | 01-09 x=359`. Hover `359,420` and read the tooltip. A canvas out of view gives its texts
  without positions, plus the reference to scroll to. `nt.canvas` forgets a text once something covers or clears it, and
  keeps none unless a front end asks.
- **Tool descriptions are short,** since every conversation pays for them. `sign_in`, and `secret` and `part` in `act`'s
  steps, are listed only when a person granted secrets; they add about 510 bytes then.
- **A sign-in is one call.** When `open`, or an `act` leading there, ends on a sign-in form that a granted secret fits,
  the last line says `sign_in fits this page, secret: okta`. `open` and `sign_in` took 288 bytes in
  `harness/idp/check.py`; filling the same three forms with `act` took 4 calls and 802 bytes.

`tests/agent_cost_tests.blood` holds whole tasks to a byte limit. `harness/agent/cost.mjs` does the same tasks with
Playwright's MCP server on Chromium and compares tokens, calls, time, memory and CPU.

M1 Max on battery, 2026-12-26, commit 6094294b, medians of 5 runs. Each cell: Nosferatab / Playwright's MCP server
0.0.88 with Chrome for Testing 161 / the same with the headless shell. All runs finished their task.

| Task | Tokens | Calls, ms | Peak, MB | CPU, ms |
|---|---:|---:|---:|---:|
| todo | 243 / 1,410 / 1,298 | 38 / 2,057 / 1,817 | 15 / 299 / 166 | 33 / 1,435 / 696 |
| login | 300 / 1,111 / 1,019 | 351 / 1,563 / 1,324 | 15 / 308 / 174 | 45 / 1,434 / 680 |
| misplaced | 721 / 2,314 / 2,257 | 39 / 1,548 / 1,281 | 16 / 306 / 172 | 32 / 1,364 / 666 |
| table | 446 / 1,028 / 971 | 55 / 1,173 / 939 | 19 / 362 / 235 | 42 / 1,599 / 920 |

The tool list is 1,054 against 4,071 tokens. Caveats: calls are hand-written for each server, so they don't show how
often a model goes astray. Playwright's server waits about 500 ms after each action, so times don't compare engines; the
`login` server takes 300 ms to answer. Tokens come from the public `o200k_base`, since Claude's tokenizer isn't public.

### What did the change break?

An agent checks the button it changed; `check` looks at the rest, on a phone and in dark mode, in one call, and answers
only what is wrong. Here on the [example app](../examples/app) before its fix:

```text
2 problems at 390 and 1280 px, light and dark (which look the same)
scrolls sideways:
  button.export e36 reaches x=394 of 390. It is a flex item of div.toolbar that starts from the size of its content. [390 px]
low contrast:
  button.export e36 "Export" 4.0, needs 4.5: #0a0a0a on #dc1f3a, assets/toolbar.css:1 .export
```

Brackets say where a problem shows; none means everywhere. Elements with the same problem share a line ending in
`and 5 more`. The open page is resized and then restored (size, colors, scroll), so an open menu or filled form is checked
as it stands; an app that closes its menu at another width still loses it. Up to 600 px it gets a phone's touch screen
and viewport.

It leaves out what it isn't sure of, because agents stop reading an answer that cries wolf:

| Problem | Counts | Doesn't count |
|---|---|---|
| Scrolls sideways | The boxes that start to stick out, up to three | What scrolls by itself or is cut off |
| Cut text | A line cut by the box it is written in | An ellipsis, `line-clamp`, a fade, whole lines left out, and what an outer box cuts, such as a carousel |
| Text out of its box | When the box has a border or background | A line that only reaches into the space below its letters |
| Low contrast | Below WCAG AA: 4.5, or 3 for large text | Disabled controls; text on images or gradients, with a shadow, under a filter, or hidden from screen readers; single letters such as an avatar initial |
| No name | Links, buttons and fields without one, `img` without `alt` | Hidden elements, and images in a control, whose name counts |

Background colors come from the picture, since only it knows what is really behind text. The text's own color comes from
its style, since thin letters never reach it in a picture; both must agree. `iframe` content and list items scrolled out
of sight aren't checked. No problems doesn't mean accessible, only that none of these was found. In CI, `nosferatab run`
with `"expect": "no problems"` on this step fails when there are any.

### What changed between two pictures

`diff` is the answer no other tool gives well, because only the engine knows both the pixels and their cause:

```text
1204 px differ, by up to 201 of 255
[312,478 148x38] 1204 px in div.cart e9
  button#pay e12
    padding-top 12px -> 10px, styles/button.css:14 .btn
    size 148x36 -> 148x34
  p.total e15
    y 516 -> 514, follows from padding of button#pay
```

`screenshot` with a path also saves each element's name, box, text and computed styles in a private PNG chunk (`ntRD`),
so a baseline stays one file any viewer opens. `diff` pairs the elements of both pages, keeps what the author changed,
and drops what only followed from it, such as inherited values. A baseline without that record, such as one from another
browser, still gives the regions and the element around each.

### Which file should it edit?

In a React app nobody wrote `td.price`: a component did, in one of a thousand files, and a production build calls it `r`.
Searching the class name finds five files at one read each. The browser is where element and code meet, so `layout` and
`style` say it:

```text
span#s5 e56 inline
box 39,213.88 31.11x17
component Cell (src/Table.tsx:4) in Row in Table in App
written at src/Table.tsx:15
last rendered again because of Row's useState #1: false -> true, with the same props
```

The file is that of the nearest enclosing component not from a library, since nobody edits `node_modules`. `written at`
is the JSX tag's line, which only development builds know. A profile answers why a page renders so much:

```text
React rendered 605 components again in 2 updates, 203 with the same props and state:
  Cell src/Table.tsx:4 400 times, because of its context Theme
  Row src/Table.tsx:9 200 times, because of App's useState #2. memo can't skip it, because onPick and style are new each time
```

React has no public API for this. We read its internal tree ourselves (200 lines, nothing to install, works on deployed
pages) rather than require a build plugin (absent on deployed pages) or inject React DevTools' backend (about 600 KB of
script per page). The cost is that the tree can change.

```mermaid
flowchart LR
  el[Element] -->|"__reactFiber$..."| f[React's tree: names, props, state, twin of before]
  f -->|function| v8[V8: script, line, column]
  v8 -->|source map| src["src/Table.tsx:4, Cell"]
  hook[Hook of React DevTools] -->|each update, only in a profile| n[Counts and causes]
```

- **Cause:** React keeps the on-screen and previous version of each component. Same props, different state: the state is
  the cause; otherwise look further out.
- **File:** V8 knows where the function sits in the running script; its source map leads to the written file and the
  name a build removed. The browser fetches the map itself: the page and `requests` don't see it, it gets no cross-site
  cookies, and after 2 s the answer comes without it.
- **If React changes,** a missing or different value drops that line from the answer. Checked with React 16.14, 17.0,
  18.3 and 19.3, development and production builds.
- **Cost:** `layout` takes 1 to 11 ms with it. The hook does nothing until a profile runs; updates of 600 components took
  the same time with and without it. Counting is excluded from the times `perf` reports.

Limits: the cause is that of the last render, and another update can hide it. `useState #2` also counts states of hooks
the component calls; a production build only knows `state #3`. A profile counts the page, not its frames. The hook exists
only for agents (`mcp` and `run`), where a page can see it as it can see React DevTools; under Playwright and `serve`
there is none.

Code: `engine/script/components.blood` reads the tree, `engine/inspect/source_map.blood` the maps,
`agent/driver/components.blood` builds the answer.

### Using a login from another browser

For an app behind company SSO, do what people do by hand: sign in once in a normal browser, copy the cookie, send it.
Call `session` before `open`:

```json
{ "url": "localhost:3000", "headers": { "Cookie": "sid=…", "X-Tenant": "acme" }, "storage": { "token": "…" } }
```

Better, a person saves the login in a file and the agent names only the file, so the values never enter its context:

```sh
nosferatab mcp --state login.txt          # or, for a script of steps: nosferatab run --state login.txt …
```

or `session` with `{ "url": "localhost:3000", "file": "login.txt" }`. The file can hold:

| What | Where it comes from |
|---|---|
| `curl 'https://…' -H 'cookie: …' …` | DevTools, Network, right click a request, Copy as cURL (bash). Its address names the site, unless `url` does |
| `Cookie: a=1; b=2` and other header lines, or a JSON object of them | DevTools, Network, Request Headers |
| `{ "cookies": […], "origins": […] }` | Playwright's `context.storageState({ path })`. It names its own sites, so leave out `url` |

- **Only one site gets them:** the exact origin in `url`, port included. A CDN script, a redirect elsewhere and an API on
  another host get nothing; call `session` once for each.
- **Values are never shown.** Answers, `requests` and written tests name headers and cookies, never their contents. The
  page's own scripts can read them, as in any browser: a copied header doesn't say whether its cookie was `HttpOnly`, so
  these aren't. A storage state does say, and that is kept.
- `"headers": {}` ends a site's extra headers.

This is for logins a person hands over for a test. Passwords belong in [the vault](sign-ins.md).

In a Playwright test the usual ways work as in Chromium:

```ts
test.use({ storageState: process.env.STORAGE_STATE })                      // a file, best kept out of the repository
await context.addCookies([{ name: 'sid', value: process.env.SID!, url: 'http://localhost:3000' }])
test.use({ extraHTTPHeaders: { 'x-tenant': 'acme' } })                     // these go to every site a page asks
await context.route(url => url.origin === 'http://localhost:3000',         // these to one
  route => route.fallback({ headers: { ...route.request().headers(), 'x-tenant': 'acme' } }))
```

### Without the server

To see the error message that only shows when the server fails, `mock` answers in its place:

```json
{ "url": "/api/orders", "status": 500 }
{ "url": "/api/orders", "method": "GET", "body": [{ "id": 1, "total": 12 }] }
{ "url": "https://*.example.com/*", "fail": true }
{ "url": "/api/orders", "hold": true }
```

`fail` is an unreachable server. `hold` keeps the request waiting, so a spinner can be inspected as long as needed; the
next `mock` for that address decides how it ends. `{ "url": "/api/orders" }` alone hands the address back to the server,
`*` alone all of them. A path without a site matches every site; a query string matters only if the rule has one; the
last matching rule wins.

### The session becomes a test

After an agent clicks through checkout and finds it working, `test` writes what it did since `open` as a Playwright test
to save in the project:

```ts
test('pays an order', async ({ page }) => {
  await page.goto('http://localhost:3000/cart');
  await page.getByRole('textbox', { name: 'Email', exact: true }).fill('a@b.example');
  await page.getByRole('listitem').filter({ hasText: 'Blue shirt' }).getByRole('button', { name: 'Remove', exact: true }).click();
  await expect(page.getByRole('heading', { name: 'Thank you', exact: true })).toBeVisible();
});
```

References such as `e12` and class names don't survive a redesign. So before each action the browser finds a locator
that a redesign leaves alone and that matches only this element, in this order: test id, role and name, placeholder,
text, the same within a row or section that has its own words, a hand-written `id`. Only if all fail is it a position in
the document, with a note under the test.

`expect` names what must be there at the end. Failed steps are left out. Passwords and copied logins become
`process.env…`, never values. What `evaluate` did is left out, with a note.

### Back to a saved state

For a bug nine clicks deep, `state` with `save` names the place and `restore` returns there in one call. It reopens the
page and repeats the steps with the earlier cookies, storage and mocks, and every request gets the answer it got the
first time. So the server never sees an order twice, the data is the same, and scripts and styles are the edited ones.

That is why it isn't a memory snapshot, which would hold the old code. The price: a step can fail when the edit changed
what it needs; the answer names which. A new request goes to the server if it only reads; one that could change
something is refused, and the answer counts both. IndexedDB from before the page opened can't be restored, nor can the
clock. Eight states are kept until the browser closes.

**When its login expires.** A state knows until when it is valid: a JWT says so wherever it stands, an `HttpOnly` cookie
has a date. `save` names the part that ends first; after that, `restore` sends nothing and says what ended. Most logins
don't state an end, so no state lasts more than 8 hours. To continue without redoing the steps, give the new login to
`session`, then `restore` with `fresh`:

```json
{ "tool": "session", "args": { "url": "localhost:3000", "headers": { "Cookie": "sid=…" } } }
{ "tool": "state", "args": { "restore": "cart", "fresh": true } }
```

Cookies, headers and stored items with the same names get the new values; all else stays. Without `fresh`, a state comes
back with its old login.

| Risk | What happens |
|---|---|
| The new value goes to a site that didn't have the old one | Refused. A state takes logins only for origins it had one for, and the origin it opens |
| The new login is another user's, while the page shows and stores the first one's | Refused if tokens or Basic logins identify the user. If not, as with a plain session id, the answer says nobody can tell; redo the steps as the new user |
| A recorded answer brings the old cookie back | Replaced names are removed from recorded answers |
| The old token is in a recorded answer's body | It can't be replaced. The answer says so, and the state ends when that token does |
| Values end up on disk | States live only in the browser's memory. An expired value is dropped at the next command. A browser with `--profile` stops saving the profile once it takes a login from `session` or restores a state, so the person's own sign-ins stay unchanged |
| Values end up in answers | Named, never shown, as with `session` |

## Playwright

Existing scripts run unchanged, through CDP, both ways Playwright offers:

```js
const browser = await chromium.launch({ executablePath: '/path/to/nosferatab' });
const other = await chromium.connectOverCDP('http://localhost:9222');   // after `nosferatab serve`
```

In a project, `launchOptions: { executablePath }`, as in `harness/playwright/playwright.config.ts`.

Covered: targets and contexts (`Browser`, `Target` with flat sessions, `Page` lifecycle); isolated worlds, where
Playwright's selector engine runs in a second global on the same document; `Runtime`, `Debugger` and `Profiler`, answered
by V8's own inspector; `Input.dispatch*`, `DOM.getContentQuads`, `DOM.scrollIntoViewIfNeeded`; `Network` and `Fetch` for
`page.route`; `Page.captureScreenshot`, `Emulation`, `Accessibility`, `Page.startScreencast`. An unsupported command gets
an error naming it, never an empty success. A set of ordinary Playwright scripts must pass on both browsers.

**Traces.** `browser.startTracing(page)` and `browser.stopTracing()` record a trace that Chrome DevTools' Performance panel
opens: parsing, scripts, timers, events, style, layout, paint, garbage collection, V8 samples, layout shifts and largest
content. No screenshots, no network track; one page per connection at a time. `agent/driver/trace.blood` writes it.

**Passkeys.** Chromium's virtual authenticator works as in its own guide. Nothing leaves the browser's memory and the
machine's keys are never asked:

```js
const session = await page.context().newCDPSession(page)
await session.send('WebAuthn.enable')
await session.send('WebAuthn.addVirtualAuthenticator', { options: {
  protocol: 'ctap2', transport: 'internal', hasResidentKey: true, hasUserVerification: true, isUserVerified: true,
} })
```

The page must be on a name such as `localhost`, not an address such as `127.0.0.1`. The device lasts as long as the
session.

**Cameras.** By default `getUserMedia` fails with `NotFoundError`, as Chromium does on a machine without a camera.
Chromium's test switches work the same here:

```js
await chromium.launch({ args: ['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream'] })
```

The first fakes one camera, three microphones and three speakers with Chromium's names; the second lets every page use
them, as `context.grantPermissions(['camera', 'microphone'])` also does. The camera shows Chromium's green test picture at
the requested size, in `video` elements, screenshots and `drawImage`. A real device is never opened.
`canvas.captureStream()` works. Nothing sounds; `RTCPeerConnection`, `MediaRecorder` and `AudioContext` are missing.

**Server request logs.** A page reopened in a new context gets the scripts, style sheets and fonts of its last visit
along with its document. The page, Playwright's events, HAR files and traces show each request when the page makes it;
the server sees it sooner, and after a new build may see one request per old file. Tests that count requests at the
server can turn this off with `launchOptions: { args: ['--no-early-requests'] }`. API calls are never sent early.

**Faster edits with Vite on a Mac.** Vite's file watcher waits 100 ms on macOS before telling the page a file changed, in
any browser. Without fsevents it hears at once: 5 ms instead of 121 on an M1 Max.

```js
// vite.config.js
export default defineConfig({
  server: { watch: { useFsEvents: false, usePolling: false } },
})
```

Both are needed: without `usePolling: false` Vite checks every file 10 times a second. It keeps a file descriptor per
watched file, so for tens of thousands of files raise `ulimit -n` or keep the default. `harness/perf/loop/measure.mjs
--only dev` measures both.

**Compiled scripts.** Each worker starts a new Node and a new browser, and Playwright starts a new worker after every
failed test; both recompile the same scripts. Two settings keep compiled code in a folder that survives runs:
`NODE_COMPILE_CACHE=FOLDER` for Playwright's own scripts, 0.2 s of a 7 s run, and `nosferatab compile` for the app's, a
quarter of a new browser's processor time on its first page ([Compiled scripts](compiled-scripts.md)).

## Recordings for a pull request

GitHub plays both MP4 (H.264) and WebM (VP8) in a pull request's text. A file may be 10 MB on a free plan and 100 MB on a
paid one; GitHub recommends H.264.

**On a Mac,** the browser writes an MP4 of each test itself, without Playwright's ffmpeg. Use this `test` in place of
Playwright's:

```js
import { test as base } from '@playwright/test'

export const test = base.extend({
  page: async ({ page }, use, info) => {
    const path = info.outputPath('proof.mp4')
    const session = await page.context().newCDPSession(page)
    await session.send('Nosferatab.startVideo', { path })
    await use(page)
    await session.send('Nosferatab.stopVideo')
    await info.attach('proof', { path, contentType: 'video/mp4' })
  },
})
```

`gh pr comment NUMBER --body 'Orders can be sorted again' --attach test-results/…/proof.mp4` posts it, and
`nosferatab compare before.mp4 after.mp4` finds where two runs first differ. `path` must be absolute, in the working
folder or the temporary one. `fps` defaults to 30.

**On Linux** there is no H.264 encoder yet, only a lossless one: 26 tests took 136 MB, the largest 14 MB. Use Playwright's
`video: 'on'` there; its WebM files took 1.5 MB for the same tests.

```js
const context = await browser.newContext({ recordVideo: { dir: 'videos', size: { width: 1280, height: 720 } } });
```

Without `size`, Playwright shrinks the video to fit 800x800. The file is complete once the context closes. In the body
file the video's line must stand alone, or GitHub shows a link instead of a player:

```sh
printf 'The checkout after this change:\n\n![](videos/checkout.webm)\n' > body.md
gh pr comment 123 --body-file body.md --attach videos/checkout.webm
```

**Which video setting for CI.** `video: 'retain-on-failure'` records every test and deletes passing ones, so it costs as
much as `'on'`: a fifth of the time in a suite of 27 short tests, mostly Playwright's encoder. `video: 'on-first-retry'`
with `retries: 1` records only failed tests while they rerun; that video shows the second try, so a flaky test may pass
in it. A recorded page skips waits like any other except while something moves, so videos show no dead time. The same 27
tests take 7.2 s with `video: 'off'` and 9.4 s with `'on'` (Chromium: 16.1 and 17.7 s, Linux). While tests pass,
`'on-first-retry'` costs no more than `'off'`: the fast choice for a full suite in CI.

## Chrome DevTools

Start `nosferatab serve --port 9222 --allow-origin devtools://devtools`, take a page's `webSocketDebuggerUrl` from
http://127.0.0.1:9222/json/list, and open `devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:9222/devtools/page/ID`
in Chrome. Console and Elements work. Without `--allow-origin`, connections from web pages are refused, since any page you
visit could otherwise drive the browser.

## Command line

### Is the new deployment still right?

    nosferatab compare https://app.example https://preview.app.example \
      --state before.json --state after.json --path / --path /orders --hide .clock --out check

Opens each path in both deployments, waits for its data and the end of animations, and reports which elements and styles
changed and what fails only in the new one: script errors, requests, status codes, redirects such as to the sign-in.
`check/` gets both pictures of every page, one marking the change in both, and `report.md`. The answer's last line is a
`gh pr comment` command that posts report and pictures to a pull request. Exit 0: nothing changed. 5: something did. 3: a
page couldn't open.

`--state` files are what Playwright's `context.storageState({ path })` writes after a sign-in. Cookies go only to their
own sites, so two deployments usually need one each. The report omits query strings of the two addresses; paths, elements
and texts that changed are in it.

### Is it the page or the engine?

`compare --reference chromium` opens the page in an installed Chromium too, and explains the difference like `diff`:

```text
$ nosferatab compare shop.html --reference chromium --out out
Chromium -> nosferatab (Chrome/161.0.8219.4, pictures in out)
914 px differ, by up to 255 of 255
[11,8 13x49] 355 px in body e5
  div.side e6
    size 18x102 -> 18x46.6562, the styles are the same, so the layout differs
[9,74 37x33] 317 px
  div.side e6, as above
[9,129 37x12] 242 px
  html e3
    size 1280x160 -> 1280x104.656
  body e5
    size 1264x136 -> 1264x80.6562
  p e8
    y 126 -> 70.6562, follows from the box of div.side
not supported yet: css.property.text-orientation
```

Chromium gets a fresh profile and is driven over its debugging pipe. A script reads each element's box and computed
styles into the same record baselines carry, so `chromium.png` also works as a `diff` baseline. When a box changes size
everything around it moves, so only boxes nothing before or around them explains are named. It needs Chromium and is much
slower than `diff`, so it runs only when asked.

### A picture

```text
nosferatab capture URL --viewport 1280x720 --dpr 1 --out DIR [--full-page] [--wait load|idle]
```

Writes `screenshot.png`, `geometry.json`, `styles.json` and `report.json`. `harness/CONTRACT.md` defines the first three
and when the picture is taken: two frames after `load`, and not while `html` has the class `reftest-wait`. `report.json`
holds the ledger, uncaught script errors, console output and stage times; `exact` is false when a gap or uncaught error
can have changed the picture. Exit codes: 0 done, 2 bad arguments, 3 load failed, 4 timed out.

### Waiting

| Condition | Meaning |
|---|---|
| `load` | The `load` event has fired |
| `idle` | `load`, no request in flight, no timer due within 50 ms, no task queued |
| `stable` | `idle`, fonts and images ready, and two identical frames in a row |

With virtual time, `idle` jumps over waits instead of sitting through them, so a 300 ms transition costs only the frames
asked for.
