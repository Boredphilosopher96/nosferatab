# Agent surface

## The problem

**A person looks at a page and sees at once that the button is 2 px too low. What does an agent see?**

A picture, some thousands of tokens, and no reason. It then guesses which rule is at fault, edits,
and takes another picture. The surface below is built to answer the next question in the same reply:
*what* differs, *where* it is in the document, and *which line of CSS* did it.

Four rules shape every command:

1. **Small by default.** Text first, pictures on request, and a `since` marker to get only news.
2. **No sleeping.** The engine knows when nothing is left to do, so waiting is a condition and never
   a duration.
3. **Repeatable.** Virtual time, a fixed random seed and fixed fonts are the default for tests.
4. **Errors say what to do.** `covered: #save is under div.modal, close it or click there`.

## Four ways in, one set of commands

All of them translate to `nt.proto.Command`.

| Front end | For | Package |
|---|---|---|
| `nosferatab mcp` | Agents, over stdio | `nt.mcp` |
| `nosferatab serve --port 9222` | Playwright and Puppeteer, over CDP | `nt.cdp` |
| `nosferatab serve --allow-origin devtools://devtools` | Chrome's DevTools too, see below | `nt.cdp` |
| `nosferatab <command>` | Scripts and CI | `app` |

## Is the new deployment still right?

    nosferatab compare https://app.example https://preview.app.example \
      --state before.json --state after.json --path / --path /orders --hide .clock --out check

opens each page in both deployments, waits for its data and the end of its animations, and says which elements and
styles changed and what fails only in the new one: script errors, requests, status codes, and pages that lead
elsewhere, such as to the sign-in. `check/` gets both pictures of every page, one that shows the change in both,
and `report.md`. The last line of the answer is a `gh pr comment` command that puts report and pictures into a pull
request. It exits with 0 if nothing changed, 5 if something did and 3 if a page could not be opened.

The files of `--state` are what Playwright's `context.storageState({ path })` writes after a sign-in. Cookies only go
to the sites they belong to, so two deployments mostly need one each. The report leaves out what follows a `?` in
the two addresses, but paths, elements and texts that changed are in it.

## Recordings for a pull request

On a Mac the browser itself can write an MP4 file of each test, without Playwright's ffmpeg. Use this `test` in place
of Playwright's:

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

`gh pr comment NUMBER --body 'Orders can be sorted again' --attach test-results/…/proof.mp4` shows it in the pull
request, and `nosferatab compare before.mp4 after.mp4` tells where two runs first differ. `path` has to be absolute, in
the working folder or the one for temporary files. `fps` is 30 unless you name another.

On Linux there is no H.264 encoder yet, only one that keeps every sample: 26 tests took 136 MB, the largest 14 MB.
Use Playwright's `video: 'on'` there. Its WebM files took 1.5 MB for the same tests, and GitHub shows them too.

## Signing in with a passkey

Chromium's virtual authenticator works as in its own guide. Nothing leaves the browser's memory, and the keys of the
computer are never asked:

```js
const session = await page.context().newCDPSession(page)
await session.send('WebAuthn.enable')
await session.send('WebAuthn.addVirtualAuthenticator', { options: {
  protocol: 'ctap2', transport: 'internal', hasResidentKey: true, hasUserVerification: true, isUserVerified: true,
} })
```

The page has to be on a name, such as `localhost`, not on an address such as `127.0.0.1`. The device lasts as long as the
session.

## Using a login from another browser

**The app at `localhost:3000` only works with a session, and signing in goes through a company's SSO. How does a test
get in?** The way people do it by hand: sign in once in a normal browser, copy the cookie, and send it along.

An agent calls `session` before `open`:

```json
{ "url": "localhost:3000", "headers": { "Cookie": "sid=…", "X-Tenant": "acme" }, "storage": { "token": "…" } }
```

Better, a person saves the login in a file, and the agent names only the file, so the values never enter its context:

```sh
nosferatab mcp --state login.txt          # or, for a script of steps: nosferatab run --state login.txt …
```

or `session` with `{ "url": "localhost:3000", "file": "login.txt" }`. The file can hold:

| What | Where it comes from |
|---|---|
| `curl 'https://…' -H 'cookie: …' …` | DevTools, Network, right click on a request, Copy as cURL (bash). Its address says which site, unless `url` does |
| `Cookie: a=1; b=2` and other lines of headers, or an object of them in JSON | DevTools, Network, Request Headers |
| `{ "cookies": […], "origins": […] }` | Playwright's `context.storageState({ path })`. It names its sites itself, so `url` stays out |

- **Only one site gets them.** Headers, cookies and storage belong to the exact origin in `url`, with its port. A script
  from a CDN, a redirect to somewhere else and an API on another host get nothing. Call `session` once for each.
- **Values are never told.** Answers, `requests` and written tests name headers and cookies, but not what is in them.
  A page's own scripts can read them, as in any browser: a header that is copied doesn't say whether its cookie was
  `HttpOnly`, so these are not. A storage state says it, and it is kept.
- `"headers": {}` ends the extra headers of a site.

This is for logins that a person hands over for a test. Passwords belong in [the vault](sign-ins.md).

**And in a Playwright test?** The usual ways work as in Chromium:

```ts
test.use({ storageState: process.env.STORAGE_STATE })                      // a file, best kept out of the repository
await context.addCookies([{ name: 'sid', value: process.env.SID!, url: 'http://localhost:3000' }])
test.use({ extraHTTPHeaders: { 'x-tenant': 'acme' } })                     // these go to every site a page asks
await context.route(url => url.origin === 'http://localhost:3000',         // these to one
  route => route.fallback({ headers: { ...route.request().headers(), 'x-tenant': 'acme' } }))
```

## Without the server

**How do you look at an error message that only shows when the server fails?** `mock` answers in its place:

```json
{ "url": "/api/orders", "status": 500 }
{ "url": "/api/orders", "method": "GET", "body": [{ "id": 1, "total": 12 }] }
{ "url": "https://*.example.com/*", "fail": true }
{ "url": "/api/orders", "hold": true }
```

`fail` is a server that can't be reached. `hold` keeps the request waiting, so a spinner can be looked at for as long as
needed, and the next `mock` for this address decides how it ends. `{ "url": "/api/orders" }` alone gives the address back
to the server, and `*` alone all of them. A path without a site counts on every site, what follows a `?` only if the rule
has one, and the last rule that fits wins.

## The session becomes a test

**An agent has just clicked through the checkout and found it working. What is left of that tomorrow?** `test` writes
what it did since `open` as a Playwright test, which it saves in the project:

```ts
test('pays an order', async ({ page }) => {
  await page.goto('http://localhost:3000/cart');
  await page.getByRole('textbox', { name: 'Email', exact: true }).fill('a@b.example');
  await page.getByRole('listitem').filter({ hasText: 'Blue shirt' }).getByRole('button', { name: 'Remove', exact: true }).click();
  await expect(page.getByRole('heading', { name: 'Thank you', exact: true })).toBeVisible();
});
```

The agent worked with references such as `e12`, or with a class name. Neither lasts. So before each action the browser
looks for a way to the element that a redesign leaves alone, and that finds only this one: a test id, then its role and
name, its placeholder, its text, the same within a row or section that has words of its own, and an `id` that a
person wrote. Only when all of that fails is it a place in the document, and then a note under the test says so.

`expect` names what has to be there at the end. Steps that failed are left out. Passwords and copied logins are
`process.env…`, never their values. What `evaluate` did is left out too, with a note.

## Back to a saved state

**The bug shows after nine clicks. How does an agent look at it again after each edit?** `state` with `save` gives the
place a name, `restore` gets there in one call. It opens the page again and repeats the steps, with the cookies, storage
and mocks from before, and every request gets the answer it got the first time. So the server hears no order twice, the
data is the same, and the scripts and styles are the edited ones.

That is why it isn't a copy of the memory: a copy would hold the old code. The price is that a step can fail when the
edit changed what it needs, and the answer then says which one. A new request goes to the server if it only
reads. One that could change something there is refused, and the answer counts both. Databases (IndexedDB) that a page had before it opened can't be put back, and the clock isn't either.
Eight states are kept until the browser closes.

### When its login runs out

**A state was saved before lunch. Afterwards every request in it answers 401. Is that the bug?** No, the login that it
holds has ended. So a state knows until when it is good: a token (JWT) says so itself, wherever it stands, and an
`HttpOnly` cookie has a date. `save` names the part that ends first. After that, `restore` sends nothing and says what
ended. Most logins say nothing of their end, so no state lasts longer than 8 hours.

**Must all the steps be done again then?** No. Give the new login to `session`, then `restore` with `fresh`:

```json
{ "tool": "session", "args": { "url": "localhost:3000", "headers": { "Cookie": "sid=…" } } }
{ "tool": "state", "args": { "restore": "cart", "fresh": true } }
```

Cookies, headers and stored items with the same names get the new values, and all else stays. Without `fresh`, a state
comes back with the login that it had.

| What could go wrong | What happens |
|---|---|
| The new value goes to a site that didn't have the old one | Refused. A state takes logins only for the origins it had one for, and the origin that it opens |
| The new login is another user's, while the page shows and stores what is the first one's | Refused, if tokens or Basic logins tell the user. If they don't, as with a plain session id, the answer says that nobody can tell. Do the steps again as the new user then |
| An answer recorded earlier brings the old cookie back | The names that were replaced are taken out of recorded answers |
| The old token is in the body of a recorded answer | It can't be replaced. The answer says so, and once that token ends the state is gone |
| Values end up on the disk | States are only in the browser's memory, and gone when it closes. An ended value is dropped at the next command after its end. A browser with `--profile` stops saving the profile once it takes a login from `session` or restores a state, so the person's own sign-ins stay as they were |
| Values end up in answers | They are named, never shown, as with `session` |

## A page with a camera

**A video call needs a camera, and a test machine has none. What does the page get?** By default what it gets
in Chromium on such a machine: `getUserMedia` fails with `NotFoundError`. Chromium has switches for tests, and
they do the same here:

```js
await chromium.launch({ args: ['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream'] })
```

The first makes up one camera, three microphones and three loudspeakers with Chromium's names. The second lets
every page use them. `context.grantPermissions(['camera', 'microphone'])` does too, as in Chrome with a window.
The camera shows Chromium's green test picture at the size that the page asked for, in `video` elements, in
screenshots and through `drawImage`. A real camera or microphone is never opened, with or without the switches.

`canvas.captureStream()` works everywhere. Nothing sounds, and `RTCPeerConnection`, `MediaRecorder` and
`AudioContext` are missing.

## Chrome's DevTools

Start `nosferatab serve --port 9222 --allow-origin devtools://devtools`, take the `webSocketDebuggerUrl` of a
page from http://127.0.0.1:9222/json/list and open
`devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:9222/devtools/page/ID` in Chrome.
The Console and Elements panels work. Without `--allow-origin`, connections from web pages are refused,
since any page you visit could otherwise drive the browser.

## Commands for agents

To give an agent the browser, register `nosferatab mcp` as a stdio server, for example with
`claude mcp add nosferatab -- /path/to/nosferatab mcp`.

A script that runs for 15 s without a pause is stopped (`script_stopped`). `--script-limit MS` changes that, and 0
turns it off. Under Playwright and `serve` a script runs for as long as it wants, as in Chromium.

| Tool | Answer |
|---|---|
| `open` | Title, address, an outline of the page, and what went wrong: status, console errors, failed requests |
| `act` | Clicks, hovers, drags, fills, key presses, scrolls and waits, several in one call. Waits until each target can be used, as Playwright does, and then until the page has reacted. Answers what changed |
| `snapshot` | The accessibility tree as an indented outline with references such as `e12`, of the page or one element, or only what `find` finds in it, for a heading with its section |
| `screenshot` | A PNG of the viewport, page or one element, with the list of gaps if there are any |
| `style` | Computed values, and for each the winning rule with file and line, and the rules it beat. On a React page also the component |
| `layout` | Box model, position, the rules that moved it, what clips it, what covers it, and why it has this size. On a React page also [the component](#which-file-should-it-edit), its file, and why it last rendered again |
| `check` | What is wrong with the page at 390 px and at its own width, light and dark: sideways scrolling, cut text, low contrast, missing names. `widths` names others. See [below](#what-did-the-change-break) |
| `diff` | Compares with a baseline: changed regions, the elements in them, and the style values that changed |
| `logs`, `requests` | Console, exceptions with stacks, network with timing. Filtered, and only what is new. Lines of a web worker carry its URL |
| `perf` | The one or two causes that cost the most, each with its script line and what to do, in 25 to 100 tokens. With `profile`, functions that took time and memory count too, the first five by time are listed, all times are since the profile began, and it says what the largest content was and what jumped, how far and why. Asking again tells the same profile. `detail` gives everything: time by stage, all forced layouts, long tasks, heap, garbage collection, profile (up to about 550 tokens). On a React page a profile also counts what rendered again |
| `video` | An MP4 file, plus one picture of up to nine key moments with their times, because an agent can read that and not a video. With `baseline`, tells when and where the recording first differs from an earlier one, with that part of both as one small picture |
| `evaluate` | Runs JavaScript in the page, awaits it, and answers JSON. `frame` names an `iframe`, or anything in it, to run there |
| `session` | Takes over a login from another browser: headers, cookies, `localStorage`. [More](#using-a-login-from-another-browser) |
| `mock` | Answers requests in place of the server, fails them or holds them. [More](#without-the-server) |
| `test` | What was done since `open`, as a Playwright test. [More](#the-session-becomes-a-test) |
| `state` | Saves where the page is, and gets it there again. [More](#back-to-a-saved-state) |
| `run` | Several of these in one call, in order, up to the first failure |
| `sign_in` | Only with `--secrets`. Signs in with a stored secret and answers where that led, and an outline if the page still asks something. [Sign-ins](sign-ins.md) has the design |

### What did the change break?

**An agent looks at the button that it changed. Who looks at the rest, on a phone, in dark mode?** `check` does, in
one call, and answers only what is wrong, here in the [example app](../examples/app)
before it was fixed:

```text
2 problems at 390 and 1280 px, light and dark (which look the same)
scrolls sideways:
  button.export e36 reaches x=394 of 390. It is a flex item of div.toolbar that starts from the size of its content. [390 px]
low contrast:
  button.export e36 "Export" 4.0, needs 4.5: #0a0a0a on #dc1f3a, assets/toolbar.css:1 .export
```

The words in brackets say where a problem shows, and are missing when that is everywhere. Elements with the same
problem share a line, which then ends in `and 5 more`. The page that is open is
resized and gets its size, colors and place back, so an open menu or a filled form is checked as it stands. A page can
still lose something by that, for example when an app closes its menu at another width. Up to 600 px it gets the
touch screen and the viewport of a phone.

**What does it leave out?** All that it isn't sure of, because agents stop reading an answer that cries wolf:

| Problem | Counts | Doesn't count |
|---|---|---|
| Scrolls sideways | The boxes that start to stick out, up to three | What scrolls by itself or is cut off |
| Cut text | A line that is cut by the box it is written in | An ellipsis, `line-clamp`, a fade, whole lines left out, and what a box further out cuts, such as a carousel |
| Text out of its box | When the box has a border or a background | A line that only reaches into the space below its letters |
| Low contrast | Below WCAG's level AA, 4.5, or 3 for large text | Disabled controls, text on images and gradients, with a shadow, under a filter, or hidden from screen readers, and single letters, such as the initial of a person without a photo |
| No name | Links, buttons and fields without one, and `img` without `alt` | What is hidden, and images in a control, whose name counts |

The colors come from the picture of the page and not from the styles, because only the picture knows what is really
behind a text. The text's own color comes from its style, since thin letters never reach it in a picture, and both have
to agree. What is in an `iframe`, or scrolled out of sight in a list, is not checked. No problems doesn't mean that a page
is accessible, only that none of these was found. In CI, `nosferatab run` with `"expect": "no problems"` on this step
fails when there are any.

### What it costs an agent

An agent pays for every word it reads and waits for every call. So:

- **Nothing is said twice.** `act` answers only lines that are new or say something else now, and the
  references of those that are gone. When most of the page is new, such as another view of an app, it shows
  what is new the way `open` does. Rendering gaps come with pictures, not with `open`.
- **No call only to look or to wait.** `open` answers the outline too. `act` runs the page for up to half
  a second of page time, which takes no real time when nothing is due. Requests that run by then are
  waited for, for up to 3 s. One that never ends is waited for once.
- **Long pages stay short.** A table row is one line, also when a grid keeps its pinned columns elsewhere, and a grid
  says how many of its columns are in the page. Over 4 KB with `open` and 10 KB with `snapshot`,
  siblings that are alike are folded after the fifth, and the rest is cut. `find` gets at all of it.
- **Pictures are the dearest answer.** A viewport of 1280x720 costs about 1,200 tokens, ten times what
  `layout` does. So one that is shown is drawn at about 800x450, where text stays legible, and `detail`
  gets all of it. `layout` also says how an element is out of line with the sibling beside or above it.
- **A target can be what the page says.** `text=Last 7 days` finds the element with this text or accessible
  name, so an agent opens a menu and chooses from it in one `act`, without a snapshot in between. An exact
  match beats one that ignores case, which beats a part. Controls beat plain text, and an open menu or
  dialog beats what it lies over. When several are left, the answer names them with their references.
  An action takes text that is no control, or a match in part, only after 100 ms of page time, in which
  something better can come. Playwright's `role=tab[name="Items"]` works too, and `role=searchbox` when the page
  shows only one.
- **What isn't in the document can be reached all the same.** A virtual table holds only the rows that
  show. `act` with `scroll` and `text` moves down until the text shows, in one call, and answers that row
  and the two around it. A canvas chart is only pixels, but scripts draw its texts through this engine, so
  the outline lists them with their places: `drawn at y=516: 01-01 x=308 | 01-09 x=359`. An agent hovers
  the point `359,420` and reads the tooltip. A canvas that is out of view gives its texts without places, and
  the reference to scroll to. `nt.canvas` forgets a text once something covers or clears
  it, and keeps none unless a front end asks for them.
- **Tool descriptions are short.** They are paid for in every conversation, used or not. `sign_in`, and `secret` and
  `part` in the steps of `act`, are listed only when a person granted secrets. They add about 510 bytes then.
- **A sign-in is one call.** When `open`, or an `act` that leads there, ends on a sign-in form that a granted secret
  fits, the last line says `sign_in fits this page, secret: okta`. `open` and `sign_in` took 288 bytes in
  `harness/idp/check.py`. Filling the same three forms with `act` took 4 calls and 802 bytes.

`tests/agent_cost_tests.blood` holds whole tasks to a limit in bytes. `harness/agent/cost.mjs` does the same
tasks with Playwright's MCP server on Chromium, and compares tokens, calls, time, memory and CPU.

Measured on an M1 Max on battery on 2026-12-26 at commit 6094294b, medians of 5 runs. Each cell is
Nosferatab, then Playwright's MCP server 0.0.88 with Chrome for Testing 161, then the same with the
headless shell. All runs finished their task.

| Task | Tokens | Calls, ms | Peak, MB | CPU, ms |
|---|---:|---:|---:|---:|
| todo | 243 / 1,410 / 1,298 | 38 / 2,057 / 1,817 | 15 / 299 / 166 | 33 / 1,435 / 696 |
| login | 300 / 1,111 / 1,019 | 351 / 1,563 / 1,324 | 15 / 308 / 174 | 45 / 1,434 / 680 |
| misplaced | 721 / 2,314 / 2,257 | 39 / 1,548 / 1,281 | 16 / 306 / 172 | 32 / 1,364 / 666 |
| table | 446 / 1,028 / 971 | 55 / 1,173 / 939 | 19 / 362 / 235 | 42 / 1,599 / 920 |

The tool list is 1,054 against 4,071 tokens. What to keep in mind:

- The calls are written by hand for each server. They don't show how often a model goes astray.
- Playwright's server waits about 500 ms after each action, so the times don't compare the engines. The
  server of `login` takes 300 ms to answer.
- The tokens come from a public tokenizer, `o200k_base`, because Claude's isn't public.

`snapshot` is made to be short. Wrappers without a meaning are gone, a name isn't repeated as text, and
only states that matter are told. Its roles, names and states are Chromium's, so what it calls
`button "Pay"` is what Playwright's `getByRole('button', { name: 'Pay' })` finds. `nt.inspect.outline`
writes it:

```text
form "Payment" e27
  textbox "Email" e32 value="a@b" required
  combobox "Country" e43 value="Sweden" options=["Norway", *"Sweden"]
  button "Pay" e58 disabled
paragraph e61: No account yet? | link "Join" e63 url=/join
```

What is in an `iframe` stands indented below it, whatever its origin. Its references start with the number of
the document, such as `f2e12`, and work wherever `e12` does. The number belongs to the document, so once the
frame shows another one, the reference is refused. Selectors look into frames when nothing on the page itself
matches. `act` scrolls all pages around the element and says `covered` when something on any of them is in
front. `logs` has what all documents logged. `evaluate` runs in the page, or in the document that `frame` names (`#pay iframe`, or `f2` as in `f2e12`).
`perf` adds up the page and its frames, and `diff` names what changed inside of a frame, too.

`diff` is the one that no other tool can answer well, because only the engine knows both the pixels
and their cause:

```text
1204 px differ, by up to 201 of 255
[312,478 148x38] 1204 px in div.cart e9
  button#pay e12
    padding-top 12px -> 10px, styles/button.css:14 .btn
    size 148x36 -> 148x34
  p.total e15
    y 516 -> 514, follows from padding of button#pay
```

**How can a PNG file know that?** `screenshot` with a path also saves a record of the page: each
element's name, box, text and computed styles. It sits in a private chunk (`ntRD`) of the PNG, so a
baseline stays one file that every viewer opens. `diff` pairs the elements of both pages, keeps what the
author changed, and leaves out what only followed from it, such as inherited values. A baseline without
a record, such as one from another browser, still gives the regions and the element around each.

### Which file should it edit?

An agent sees that `td.price` is too wide. In a React app nobody wrote that `td`: a component did, in one of a
thousand files, and in a production build that component is called `r`. Searching for the class name finds
five files, and each one costs a read. The browser is the only place where the element and the code that made it
meet, so `layout` and `style` say it:

```text
span#s5 e56 inline
box 39,213.88 31.11x17
component Cell (src/Table.tsx:4) in Row in Table in App
written at src/Table.tsx:15
last rendered again because of Row's useState #1: false -> true, with the same props
```

The file is that of the first component outwards that isn't a library's, because nobody edits `node_modules`. `written at`
is the line of the JSX tag, which only development builds of React know. A profile answers the other question, why a page
renders so much:

```text
React rendered 605 components again in 2 updates, 203 with the same props and state:
  Cell src/Table.tsx:4 400 times, because of its context Theme
  Row src/Table.tsx:9 200 times, because of App's useState #2. memo can't skip it, because onPick and style are new each time
```

**Where does it come from?** React has no public way to ask, so there were three options:

| Option | Gain | Cost |
|---|---|---|
| A plugin for the app's build | Exact, whatever React does | Each project has to add it, and a deployed page has none |
| React DevTools' backend | Kept up to date by React | About 600 KB of script in each page, for a user interface that nobody looks at |
| Read React's tree ourselves (chosen) | 200 lines, nothing to install, works on deployed pages | The tree is internal and can change |

```mermaid
flowchart LR
  el[Element] -->|"__reactFiber$..."| f[React's tree: names, props, state, twin of before]
  f -->|function| v8[V8: script, line, column]
  v8 -->|source map| src["src/Table.tsx:4, Cell"]
  hook[Hook of React DevTools] -->|each update, only in a profile| n[Counts and causes]
```

- **The twin gives the cause.** React keeps two versions of each component, the one on the screen and the one before.
  Where their props are the same and the state isn't, the state is the cause. Otherwise it is looked for further out.
- **The source map gives the file.** V8 knows where the function is in the script that runs, and its map leads to
  the file that a person wrote, and to the name that a build took away. The browser fetches the map itself: the page and `requests` don't see
  it, it gets no cookies of another site, and after 2 s the answer comes without it.
- **What if React changes?** Every read allows for a missing or different value, and then the answer leaves out that
  line. Checked with React 16.14, 17.0, 18.3 and 19.3, in development and production builds.
- **What does it cost?** `layout` takes 1 to 11 ms with it. The hook answers React at each update and does
  nothing until a profile runs; updates of 600 components took the same time with and without it. While a profile runs, the
  counting is left out of the times that `perf` tells.

Know these limits. A cause is that of the last render, and an update of something else can hide it. `useState #2` counts the
states of the hooks that a component calls too, and a production build only knows `state #3`. A profile counts the page, not the
frames in it. The hook is there only for agents (`mcp` and `run`), where a page can see it, as it can see React DevTools. Under
Playwright and `serve` there is none.

`engine/script/components.blood` reads the tree, `engine/inspect/source_map.blood` the maps, and
`agent/driver/components.blood` puts the answer together.

## Asking Chromium

**Is a difference the page's fault or the engine's?** `compare` opens the page in an installed Chromium
too, and explains the difference with the same machinery as `diff`:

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

Chromium gets a fresh profile and is driven over its debugging pipe. A script reads each element's box
and computed styles into the record that baselines carry, so `chromium.png` also works as a baseline for
`diff`. When a box has another size, everything around it moves, so only the boxes that nothing before
or around them accounts for are named. It needs a Chromium and is much slower than `diff`, so nothing
runs it unless asked.

## Playwright

**Can an existing Playwright script run unchanged?** Yes, through CDP, in both ways that Playwright has:

```js
const browser = await chromium.launch({ executablePath: '/path/to/nosferatab' });
const other = await chromium.connectOverCDP('http://localhost:9222');   // after `nosferatab serve`
```

In a project `launchOptions: { executablePath }` does it, as in `harness/playwright/playwright.config.ts`.

What it takes on our side:

1. **Targets and contexts:** `Browser`, `Target` with flat sessions, `Page` lifecycle events.
2. **Isolated worlds.** Playwright runs its own selector engine inside the page, in a second global
   object on the same document. That is why `Js` has worlds from the start.
3. **`Runtime`:** V8's own inspector answers this domain, and `Debugger` and `Profiler` as well.
4. **Input and geometry:** `Input.dispatch*`, `DOM.getContentQuads`, `DOM.scrollIntoViewIfNeeded`.
5. **`Network` and `Fetch`** for `page.route`, then `Page.captureScreenshot`, `Emulation`,
   `Accessibility`, `Page.startScreencast`.

**Where does the time of a test go?** `browser.startTracing(page)` and `browser.stopTracing()` record a
trace, and the Performance panel of Chrome DevTools opens it. It holds the work of the page's thread:
parsing, scripts, timers, events, style, layout, paint, garbage collection, V8's samples, layout shifts
and the largest content. It has no screenshots and no network track. One connection records one page at
a time.
`agent/driver/trace.blood` writes the events.

A command we don't support gets an error that names it, never an empty success. Success is measured
with a set of ordinary Playwright scripts that must pass on both browsers.

### Recordings in a pull request

GitHub plays both kinds of recordings in the text of a pull request: the MP4 files (H.264) of `video` and
the WebM files (VP8) that Playwright writes with `recordVideo`. A file may have 10 MB in a repository of the
free plan, and 100 MB in one of a paid plan. GitHub recommends H.264, which plays everywhere.

```js
const context = await browser.newContext({ recordVideo: { dir: 'videos', size: { width: 1280, height: 720 } } });
```

Without `size`, Playwright shrinks the video to fit 800x800. The file is complete once the context is closed.
GitHub's command line uploads it, for whoever may push to the repository. In the body file, the picture's
line must stand alone, or GitHub shows a link and no player:

```sh
printf 'The checkout after this change:\n\n![](videos/checkout.webm)\n' > body.md
gh pr comment 123 --body-file body.md --attach videos/checkout.webm
```

In Playwright's own test runner, `video: 'retain-on-failure'` records every test and deletes the files of those
that passed. The browser can't know beforehand which will pass, so this costs as much as `'on'`: in a suite of 27
short tests, a fifth of the time, most of it in Playwright's video encoder. With `video: 'on-first-retry'` and
`retries: 1` only tests that failed are recorded, while they run again. What they show is the second try, so a test
that fails only now and then may pass in its video.

A page that is recorded skips waits like any other (see [Performance](performance.md)), except while something on it
moves, so its video shows no dead time. The same 27 tests take 7.2 s with `video: 'off'` and 9.4 s with `'on'`
(Chromium: 16.1 and 17.7 s, on Linux). While tests pass, `'on-first-retry'` costs no more than `'off'`, so it is the
fast way for a full suite in CI.

Each worker starts a new Node and a new browser, and Playwright starts a new worker after every test that fails. Both
begin by compiling the same scripts again. Two settings keep what was compiled, and need a folder that stays between
runs: `NODE_COMPILE_CACHE=FOLDER` for Playwright's own scripts, 0.2 s of a run of 7 s, and `nosferatab compile` for
the app's, a quarter of the processor time of a new browser's first page (see [Compiled scripts](compiled-scripts.md)).

### Tests that read the server's request log

A page that opens again in a new context gets the scripts, style sheets and fonts of its last visit together with its
document. The page, Playwright's events, HAR files and traces show each request when the page makes it. The server sees it
sooner, and after a new build it can see one request for each old file. Tests that count requests at the server can turn
that off with `launchOptions: { args: ['--no-early-requests'] }`. API calls are never sent before the page makes them.

### Faster edits with Vite on a Mac

Vite's file watcher waits 100 ms on macOS before it tells the page that a file changed, in any browser. Without
fsevents it hears of a change at once. On an M1 Max that is 5 ms instead of 121:

```js
// vite.config.js
export default defineConfig({
  server: { watch: { useFsEvents: false, usePolling: false } },
})
```

Both are needed: without `usePolling: false` Vite then looks at every file 10 times a second. The setting keeps a file
open for each watched file, so for a repository of tens of thousands of files raise `ulimit -n` or keep the default.
`harness/perf/loop/measure.mjs --only dev` measures both ways.

## Waiting

| Condition | Meaning |
|---|---|
| `load` | The `load` event has fired |
| `idle` | `load`, plus no request in flight, no timer due within 50 ms, and no task queued |
| `stable` | `idle`, plus fonts and images are ready and two frames in a row are identical |

With virtual time, `idle` jumps over waits instead of sitting through them, so a 300 ms transition
costs only the frames we ask for.

## A picture from the command line

```text
nosferatab capture URL --viewport 1280x720 --dpr 1 --out DIR [--full-page] [--wait load|idle]
```

It writes `screenshot.png`, `geometry.json`, `styles.json` and `report.json`. `harness/CONTRACT.md`
defines the first three, and when the picture is taken: also two frames after `load`, and not while
`html` has the class `reftest-wait`. `report.json` holds the ledger, uncaught script errors, what
the page wrote with `console`, and stage times. `exact` is false when a gap or an uncaught error can have changed the picture. Exit codes:
0 done, 2 bad arguments, 3 load failed, 4 timed out.
