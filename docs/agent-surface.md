# Agent surface

What each tool answers, how to drive the browser, and where it stops.

Rules behind every answer:

1. **Small by default.** Text first, pictures on request, `since` for only news.
2. **No sleeping.** The engine knows when nothing is left to do, so a wait is a condition, never a duration.
3. **Repeatable.** Virtual time, a fixed random seed and fixed fonts by default.
4. **Errors say what to do.** `covered: #save is under div.modal, close it or click there`.

| Front end | For |
|---|---|
| `nosferatab mcp` | Agents, over stdio |
| `nosferatab serve --port 9222` | Playwright, Puppeteer and other CDP clients |
| `nosferatab <command>` | Scripts and CI |

## Commands for agents

Register `nosferatab mcp` as a stdio server: `claude mcp add nosferatab -- /path/to/nosferatab mcp`. A script running 15 s
without a pause is stopped (`script_stopped`); `--script-limit MS` changes that, 0 turns it off.

| Tool | Answer |
|---|---|
| `open` | Title, address, an outline of the page, and what went wrong: status, console errors, failed requests |
| `act` | Clicks, hovers, drags, fills, key presses, scrolls and waits, several per call. Waits until each target is usable, then until the page has reacted. Answers what changed |
| `snapshot` | The accessibility tree as an outline with references such as `e12`, of the page, one element, or what `find` matches |
| `screenshot` | A PNG of the viewport, page or one element, with any rendering gaps. `width` shows the page as on a screen that wide, then puts it back |
| `style` | Computed values, each with the winning rule's file and line and the rules it beat; on a React page, the component |
| `layout` | Box model, the rules that placed and sized it, what clips or covers it; on a React page, [the component and file](#which-file-should-it-edit) |
| `check` | What is wrong at 390 px and the page's width, or at up to eight `widths`, light and dark. [More](#what-did-the-change-break) |
| `diff` | Against a baseline: changed regions, their elements, the style values that changed |
| `logs`, `requests` | Console, exceptions with stacks, network with timing; only what is new. `look` tells [all about one call](#a-call-that-failed) |
| `perf` | The one or two costliest causes with their script lines, in 25 to 100 tokens. `profile` adds functions by time and memory; `detail` gives everything (up to about 550 tokens) |
| `video` | An MP4 plus one picture of up to nine key moments. With `baseline`: where a recording first differs from an earlier one |
| `evaluate` | Runs JavaScript in the page or the frame `frame` names, answers JSON |
| `script` | What a script with Playwright's `page` returns and logs, after as many actions and reads as it likes. [More](#many-things-in-one-call) |
| `session` | Takes a login from another browser. [More](#using-a-login-from-another-browser) |
| `mock` | Answers, fails, delays or holds requests in place of the server, or keeps a real answer. [More](#without-the-server) |
| `test` | What was done since `open`, as a Playwright test. [More](#the-session-becomes-a-test) |
| `state` | Saves where the page is and returns there. [More](#back-to-a-saved-state) |
| `run` | Several of these in order, up to the first failure |
| `sign_in` | Only with `--secrets`: signs in with a stored secret. [Sign-ins](sign-ins.md) |

The outline uses Chromium's roles, names and states, so `button "Pay"` is what `getByRole('button', { name: 'Pay' })`
finds. Frame content is indented under its `iframe`, with references like `f2e12`.

```text
form "Payment" e27
  textbox "Email" e32 value="a@b" required
  combobox "Country" e43 value="Sweden" options=["Norway", *"Sweden"]
  button "Pay" e58 disabled
paragraph e61: No account yet? | link "Join" e63 url=/join
```

### What it costs an agent

- `act` answers only what changed. It runs page time up to half a second, free when nothing is due, and waits up to 3 s
  for requests, so no call is needed just to wait.
- `open` on a page that is as it was says so in one line instead of repeating the outline.
- Long pages fold after 4 KB (`open`) or 10 KB (`snapshot`); `find` reaches the rest.
- A 1280x720 picture costs about 1,200 tokens, ten times a `layout` answer, so shown pictures are about 800x450.
- Targets can be page text: `text=Last 7 days` opens a menu and picks from it in one `act`.
- `act` with `scroll` and `text` scrolls a virtual table until the row exists. Canvas text is listed with positions
  (`drawn at y=516: 01-01 x=308`), so an agent can hover a chart point and read its tooltip.
- `sign_in` and secret steps appear in the tool list only when secrets were granted.

Nosferatab 0.1.6 / Playwright's MCP server 0.0.88 with Chromium 161, in turn on one Linux x86-64 machine with 4 cores,
31 December 2026, medians of 7 runs. `harness/agent/cost.mjs` repeats it.

| Task | Tokens | Calls, ms | Peak, MB | CPU, ms |
|---|---:|---:|---:|---:|
| todo | 249 / 1,298 | 20 / 1,928 | 53 / 296 | 20 / 950 |
| login | 300 / 1,019 | 331 / 1,355 | 55 / 295 | 30 / 870 |
| misplaced | 721 / 2,257 | 19 / 1,323 | 47 / 294 | 20 / 790 |
| table | 446 / 971 | 36 / 1,091 | 55 / 362 | 30 / 1,180 |
| audit | 1,734 / 3,724 | 97 / 1,916 | 70 / 336 | 110 / 1,200 |
| heavy dashboard | 6,207 / 23,153 | 5,342 / 8,810 | 1,088 / 1,157 | 7,250 / 8,600 |

The tool list is 1,665 against 4,071 tokens. In `audit` both sides run the same script; with `act` instead it takes us 5,869 tokens
and 19 calls. Calls are hand-written, so they don't show model mistakes; Playwright's
server waits about 500 ms after each action, so times don't compare engines.

### Many things in one call

`script` takes the calls that agents know from Playwright, with loops and conditions between them:

```js
const seen = []
const next = page.getByRole('button', { name: 'Next' })
for (;;) {
  seen.push((await page.locator('tbody tr').allInnerTexts()).length)
  if (await next.isDisabled()) break
  await next.click()
}
return seen          // answers [10,10,10,5], and "1 new error, see logs" if there was one
```

- Actions are those of `act`: real input, with the same checks and waits, and `test` and `state` know them. A single text such as
  `page.click('e12')` means what it means to the other tools; locators are strict as in Playwright.
- `page.evaluate` runs in the page. The script itself has no `document`, `fetch` or files, and a call that is missing says which exist.
  `page.accept()` before an action says yes to its dialog. `page.on` knows `pageerror` and `console`.
- A failure names line and call, followed by what was logged before: `line 2, page.click("text=Pay"): disabled: button is disabled`.
- It ends after 2 minutes or 20,000 steps, and a loop without a pause at the script limit.

The script runs in a document of its own with another origin than any page (`agent/driver/script.blood`). Only JSON goes between them,
so a hostile page can lie in its answers but can't act through the script. What it returns can still be text that a page wrote.

### What did the change break?

`check` resizes the open page to a phone and to its own width, light and dark, then restores it, and answers only what
is wrong. On the [example app](../examples/app) before its fix:

```text
2 problems at 390 and 1280 px, light and dark (which look the same)
scrolls sideways:
  button.export e36 reaches x=394 of 390. It is a flex item of div.toolbar that starts from the size of its content. [390 px]
low contrast:
  button.export e36 "Export" 4.0, needs 4.5: #0a0a0a on #dc1f3a, assets/toolbar.css:1 .export
```

It reports sideways scrolling, text cut by its own box, text out of a bordered box, contrast below WCAG AA, and controls
or images without a name. It skips what it can't be sure of (ellipses, `line-clamp`, text on images or gradients,
disabled controls, frames), so no problems doesn't mean accessible. In CI, `"expect": "no problems"` on a `run` step fails
when there are any.

### What changed between two pictures

```text
1204 px differ, by up to 201 of 255
[312,478 148x38] 1204 px in div.cart e9
  button#pay e12
    padding-top 12px -> 10px, styles/button.css:14 .btn
    size 148x36 -> 148x34
  p.total e15
    y 516 -> 514, follows from padding of button#pay
```

`screenshot` with a path stores every element's box, text and styles in a private PNG chunk (`ntRD`), so a baseline is
one ordinary file. `diff` reports what the author changed, not what followed from it. A baseline from another browser
still gives regions and their elements.

### Which file should it edit?

`layout` and `style` name the React component behind an element, even in a production build:

```text
span#s5 e56 inline
box 39,213.88 31.11x17
component Cell (src/Table.tsx:4) in Row in Table in App
written at src/Table.tsx:15
last rendered again because of Row's useState #1: false -> true, with the same props
```

A `perf` profile says why a page re-renders:

```text
React rendered 605 components again in 2 updates, 203 with the same props and state:
  Cell src/Table.tsx:4 400 times, because of its context Theme
  Row src/Table.tsx:9 200 times, because of App's useState #2. memo can't skip it, because onPick and style are new each time
```

It reads React's internal tree and the page's source maps (`engine/script/components.blood`,
`engine/inspect/source_map.blood`, `agent/driver/components.blood`), so nothing needs installing, at the risk that React
changes its internals; missing values just drop a line. Checked with React 16.14 to 19.3. `written at` needs a development
build. Only `mcp` and `run` have it, not Playwright or `serve`.

### Using a login from another browser

For an app behind SSO, sign in once in a normal browser and hand over the login. Best as a file, so values never enter
the agent's context:

```sh
nosferatab mcp --state login.txt          # or, for a script of steps: nosferatab run --state login.txt …
```

or `session` with `{ "url": "localhost:3000", "file": "login.txt" }`, or inline:

```json
{ "url": "localhost:3000", "headers": { "Cookie": "sid=…", "X-Tenant": "acme" }, "storage": { "token": "…" } }
```

The file can be a "Copy as cURL" from DevTools, header lines, or Playwright's `storageState` JSON. Values go only to the
exact origin in `url`, and answers name them but never show them. The page's own scripts can read them, as in any
browser. Passwords belong in [the vault](sign-ins.md). In Playwright tests use `storageState`, `addCookies`,
`extraHTTPHeaders` or `context.route`, as in Chromium.

### A call that failed

`requests` marks calls with a number: those of scripts and those that failed. `{ "look": 4 }` answers:

```text
#4 POST http://localhost:3000/api/orders: 500 Internal Server Error, 31 ms
sent by send src/api.ts:12, called by save src/cart.ts:18, after page.getByRole('button', { name: 'Save', exact: true }).click()
with content-type: application/json; authorization (hidden)
body 36 B: {"item":"lamp","password":"(hidden)"}
answer has content-type: application/json; x-request-id: 7f3a
answer 67 B: {"message":"no price for lamp","session_token":"(hidden)"}
```

`mock` with `{ "keep": 4 }` gives that answer from now on, without the server. `test` puts the mock before the step that
sent the call, so the written test fails the same way each time.

- **Hidden**: cookies, `Authorization`, copied logins, typed passwords, and fields named like a secret (`password`, `token`,
  `apiKey`). A secret under another name can slip through, so read a kept answer before you commit it.
- **Limits**: 1 KB of what was sent and 2 KB of the answer are shown. The last 200 calls and 4 MB are kept, failures
  longest. `keep` takes text answers of up to 64 KB. In `keep`, `url` widens the address, such as `/api/orders/*`.

### Without the server

```json
{ "url": "/api/orders", "status": 500 }
{ "url": "/api/orders", "method": "GET", "body": [{ "id": 1, "total": 12 }] }
{ "url": "https://*.example.com/*", "fail": true }
{ "url": "/api/orders", "hold": true }
{ "url": "/api/orders", "status": 503, "times": 1 }
{ "url": "/api/orders", "delay": 30000 }
```

`fail` is an unreachable server; `hold` keeps a request waiting until the next `mock` for that address decides. `{ "url":
"/api/orders" }` alone hands it back to the server. The last matching rule wins.

`times` answers only so many requests and then lets the server answer, to test a retry. `delay` is in ms and goes with an answer,
`fail` or `keep`; alone, the server's own answer comes late. The page's clock jumps ahead, so 30 s take no real time here, but the
written test does wait.

### Dialogs, downloads and popups

- **Dialogs** never wait. `confirm()` and `prompt()` get no, and the answer says so. For yes, put `accept` before the
  action, with `text` for a prompt. It holds for one dialog and one call:
  `{ "steps": [{ "do": "accept" }, { "do": "click", "target": "text=Delete" }] }`. `alert` and `beforeunload` close at once.
- **Downloads** go to a folder of their own in the temporary one, and the answer has the path: `saved rows.csv, 4.1 KB:
  /tmp/nosferatab-1f0c2a9b/rows.csv`. It waits up to a minute for the file, less if the server falls silent. On a Mac the
  sandbox keeps only names of data (`.csv`, `.pdf`, `.xlsx`); others are saved under a number.
- **Popups** are pages with a number: `opened page 2: …`, then `"page": 2`. After a sign-in that closes its own window the
  answer says `page 2 closed itself`, and page 1 goes on.

### The session becomes a test

`test` writes what the agent did since `open` as a Playwright test, with locators a redesign leaves alone (test id, role
and name, placeholder, text) and a note where none was found:

```ts
test('pays an order', async ({ page }) => {
  await page.goto('http://localhost:3000/cart');
  await page.getByRole('textbox', { name: 'Email', exact: true }).fill('a@b.example');
  await page.getByRole('listitem').filter({ hasText: 'Blue shirt' }).getByRole('button', { name: 'Remove', exact: true }).click();
  await expect(page.getByRole('heading', { name: 'Thank you', exact: true })).toBeVisible();
});
```

Failed steps and `evaluate` are left out, also those of a `script`; passwords and copied logins become `process.env…`.

### Back to a saved state

`state` with `save` names the place; `restore` reopens the page and repeats the steps, answering every request as the
first time, so the server never sees an order twice while scripts and styles are the edited ones. Save *after* the bug
shows, then only restore. A new request that could change server data is refused. IndexedDB from before the page opened
and the clock aren't restored. Eight states are kept, in memory only, until the browser closes.

A state expires with its login (a JWT's or cookie's end, else 8 hours). To continue, give a new login to `session`, then
`restore` with `fresh`. A state takes new logins only for origins it had one for, refuses a different user when tokens
identify one, and never saves to a `--profile`.

## Playwright

Existing scripts run unchanged:

```js
const browser = await chromium.launch({ executablePath: '/path/to/nosferatab' });
const other = await chromium.connectOverCDP('http://localhost:9222');   // after `nosferatab serve`
```

An unsupported CDP command fails naming itself, never with an empty success.

- **Traces:** `browser.startTracing(page)` / `stopTracing()` record what Chrome DevTools' Performance panel opens: scripts,
  style, layout, paint, garbage collection, requests and, if asked for, screenshots.
- **Passkeys:** Chromium's virtual authenticator (`WebAuthn.addVirtualAuthenticator`) works; use `localhost`, not
  `127.0.0.1`.
- **Cameras:** `--use-fake-device-for-media-stream` and `--use-fake-ui-for-media-stream` give Chromium's fake devices and
  test picture. No `RTCPeerConnection`, `MediaRecorder` or `AudioContext`.
- **Tests that count requests at the server:** a reopened page requests its known scripts, sheets and fonts early, and a new
  context takes files that can't change (`immutable`, or a digest in the name) from an earlier one; turn both off with `launchOptions: { args: ['--no-early-requests'] }`.
- **Vite on a Mac:** its watcher waits 100 ms in any browser. `server: { watch: { useFsEvents: false, usePolling: false } }`
  cuts a change from 121 ms to 5; both settings are needed, and each watched file holds a descriptor.
- **A test fails, here only?** `nosferatab recheck [--chromium PATH] [-- COMMAND]` runs the last run's failures again here and in
  Chromium, and says for each which is at fault. Exit 0 when all pass here now, else 1.
- **Short runs, such as one test after an edit:** `nosferatab quick -- npx playwright test -g "sorts"` starts Playwright's workers
  while it reads your configuration and while a set-up project runs ([why](performance.md#playwrights-own-start)).
- **Suites that start many browsers:** `NODE_COMPILE_CACHE=FOLDER` keeps Playwright's compiled scripts. Those of the app
  are [kept by themselves](compiled-scripts.md).

## Puppeteer, Lighthouse and Chrome DevTools MCP

```js
const browser = await puppeteer.launch({ executablePath: '/path/to/nosferatab' });
```

```sh
npx chrome-devtools-mcp@latest --headless --executablePath /path/to/nosferatab
```

Lighthouse runs on a Puppeteer page: `lighthouse(url, {}, undefined, await browser.newPage())`. CI runs all three, in the
versions that `harness/playwright/package.json` pins. What Chromium does and we don't:

- **Slower networks and CPUs** are refused. Offline works, and so does Lighthouse's default, which only calculates a slow phone.
- **Issues** in the DevTools sense are never reported, so Lighthouse's `inspector-issues` always passes.
- **Emulated vision deficiencies and idle states, extensions and WebMCP** are refused.

**Chrome DevTools:** `nosferatab serve --port 9222 --allow-origin devtools://devtools`, then open
`devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:9222/devtools/page/ID` with the ID from
http://127.0.0.1:9222/json/list. Console and Elements work. Without `--allow-origin`, web pages can't connect, since any
page you visit could otherwise drive the browser.

## Recordings for a pull request

On a Mac the browser writes an MP4 of each test itself. Use this `test` in place of Playwright's:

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

`path` must be absolute, in the working or temporary folder. Post with
`gh pr comment NUMBER --body-file body.md --attach FILE`, with the video's line alone in the body or GitHub shows a link.
`nosferatab compare before.mp4 after.mp4` finds where two runs first differ.

On Linux there is no H.264 encoder yet (26 tests took 136 MB); use Playwright's `video: 'on'` there (1.5 MB).

For CI, `video: 'on-first-retry'` with `retries: 1` costs nothing while tests pass, unlike `'retain-on-failure'`, which
records everything. Its video shows the retry, so a flaky test may pass in it.

## Command line

**`compare`: is the new deployment still right?**

    nosferatab compare https://app.example https://preview.app.example \
      --state before.json --state after.json --path / --path /orders --hide .clock --out check

Reports changed elements and styles, and what fails only in the new one (script errors, requests, status codes,
redirects), with pictures and `report.md` in `check/`, and a `gh pr comment` line to post them. Exit 0: unchanged, 5:
changed, 3: a page didn't open. `--state` files come from Playwright's `storageState`.

**`compare --reference chromium`: page or engine?** Opens the page in an installed Chromium and explains the difference
like `diff`, naming only boxes that nothing around them explains. Slow, so only on request.

**`capture`:**

```text
nosferatab capture URL --viewport 1280x720 --dpr 1 --out DIR [--full-page] [--wait load|idle]
```

Writes `screenshot.png`, `geometry.json`, `styles.json` (defined in `harness/CONTRACT.md`) and `report.json` with gaps,
errors, console output and stage times; `exact` is false when something may have changed the picture. Exit codes: 0 done,
2 bad arguments, 3 load failed, 4 timed out.

| Wait | Meaning |
|---|---|
| none given | `load`, its requests answered (3 s at most), and 500 ms of page time for what an app draws after `load` |
| `load` | The `load` event has fired |
| `idle` | `load`, no request in flight, no timer due within 50 ms, no task queued |
| `stable` | `idle`, fonts and images ready, and two identical frames in a row |

With virtual time, waits are skipped, not sat through.
