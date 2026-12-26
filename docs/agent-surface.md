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
| `nosferatab run steps.json` | A whole flow in one call | `app` |

## Chrome's DevTools

Start `nosferatab serve --port 9222 --allow-origin devtools://devtools`, take the `webSocketDebuggerUrl` of a
page from http://127.0.0.1:9222/json/list and open
`devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:9222/devtools/page/ID` in Chrome.
The Console and Elements panels work. Without `--allow-origin`, connections from web pages are refused,
since any page you visit could otherwise drive the browser.

## Commands for agents

To give an agent the browser, register `nosferatab mcp` as a stdio server, for example with
`claude mcp add nosferatab -- /path/to/nosferatab mcp`. `requests` follows
as the engine learns it.

A script that runs for 15 s without a pause is stopped (`script_stopped`). `--script-limit MS` changes that, and 0
turns it off.

| Tool | Answer |
|---|---|
| `open` | Status, title, console errors, failed requests, time to load, ledger |
| `act` | A click, hover, fill, key press or scroll. Waits until the target can be used, as Playwright does. Replies with the lines of the snapshot that changed |
| `snapshot` | The accessibility tree as an indented outline with references such as `e12` |
| `screenshot` | A PNG of the viewport, page or one element, with `exact` or the list of gaps |
| `style` | Computed values, and for each the winning rule with file and line, and the rules it beat |
| `layout` | Box model, position, what clips it, what covers it, and why it has this size |
| `diff` | Compares with a baseline: changed regions, the elements in them, and the style values that changed |
| `logs`, `requests` | Console, exceptions with stacks, network with timing. Filtered, and only what is new |
| `perf` | The one or two causes that cost the most, each with its script line and what to do, in 25 to 100 tokens. With `profile`, functions that took time and memory count too, and it says what the largest content was and what jumped, how far and why. `detail` gives everything: time by stage, all forced layouts, long tasks, heap, profile (up to about 550 tokens) |
| `video` | An MP4 file, plus one picture of up to nine key moments with their times, because an agent can read that and not a video |
| `evaluate` | Runs JavaScript in the page, awaits it, and answers JSON |
| `run` | Several of these in one call, in order, up to the first failure |
| `advance` | Moves page time on, for timers and animations, or jumps to the end of all animations. Replies as `act` does |

`snapshot` is made to be short. Wrappers without a meaning are gone, a name isn't repeated as text, and
only states that matter are told. Its roles, names and states are Chromium's, so what it calls
`button "Pay"` is what Playwright's `getByRole('button', { name: 'Pay' })` finds. `nt.inspect.outline`
writes it:

```text
form "Payment" e27
  textbox "Email" e32 value="a@b" required
  combobox "Country" e43 value="Sweden" options=["Norway", *"Sweden"]
  button "Pay" e58 disabled
paragraph e61: No account yet?
  link "Join" e63 url=/join
```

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

## Asking Chromium

**Is a difference the page's fault or the engine's?** `compare` opens the page in an installed Chromium
too, and explains the difference with the same machinery as `diff`:

```text
$ nosferatab compare shop.html --reference chromium --out out
Chromium -> nosferatab (Chrome/161.0.8219.4, pictures in out)
2540 px differ, by up to 255 of 255
[255,132 254x34] 2540 px in body e8
  div.side e21
    size 18x26.6719 -> 1280x18, the styles are the same, so the layout differs
not supported yet: css.property.writing-mode
```

Chromium gets a fresh profile and is driven over its debugging pipe. A script reads each element's box
and computed styles into the record that baselines carry, so `chromium.png` also works as a baseline for
`diff`. When a box has another size, everything around it moves, so only the boxes that nothing before
or around them accounts for are named. It needs a Chromium and is much slower than `diff`, so nothing
runs it unless asked.

## Playwright

**Can an existing Playwright script run unchanged?** That is the goal, reached through CDP:

```js
const browser = await chromium.connectOverCDP('http://localhost:9222');
```

`chromium.launch({ executablePath })` should work too, once we accept Chromium's launch flags and
`--remote-debugging-pipe`.

What it needs from us, in order:

1. **Targets and contexts:** `Browser`, `Target` with flat sessions, `Page` lifecycle events.
2. **Isolated worlds.** Playwright runs its own selector engine inside the page, in a second global
   object on the same document. That is why `Js` has worlds from the start.
3. **`Runtime`:** V8's own inspector answers this domain, and `Debugger` and `Profiler` as well.
4. **Input and geometry:** `Input.dispatch*`, `DOM.getContentQuads`, `DOM.scrollIntoViewIfNeeded`.
5. **`Network` and `Fetch`** for `page.route`, then `Page.captureScreenshot`, `Emulation`,
   `Accessibility`, `Page.startScreencast`.

**Where does the time of a test go?** `browser.startTracing(page)` and `browser.stopTracing()` record a
trace, and the Performance panel of Chrome DevTools opens it. It holds the work of the page's thread:
parsing, scripts, timers, events, style, layout, paint, V8's samples, layout shifts and the largest
content. It has no screenshots and no network track. One connection records one page at a time.
`agent/driver/trace.blood` writes the events.

A command we don't support gets an error that names it, never an empty success. Success is measured
with a set of ordinary Playwright scripts that must pass on both browsers.

## Waiting

| Condition | Meaning |
|---|---|
| `load` | The `load` event has fired |
| `idle` | `load`, plus no request in flight, no timer due within 50 ms, and no task queued |
| `stable` | `idle`, plus fonts and images are ready and two frames in a row are identical |

With virtual time, `idle` jumps over waits instead of sitting through them, so a 300 ms transition
costs only the frames we ask for.

## Command line for milestone 1

```text
nosferatab capture URL --viewport 1280x720 --dpr 1 --out DIR [--full-page] [--wait load|idle]
```

It writes `screenshot.png`, `geometry.json`, `styles.json` and `report.json`. `harness/CONTRACT.md`
defines the first three, and when the picture is taken: also two frames after `load`, and not while
`html` has the class `reftest-wait`. `report.json` holds the ledger, uncaught script errors, what
the page wrote with `console`, and stage times. `exact` is false when a gap or an uncaught error can have changed the picture. Exit codes:
0 done, 2 bad arguments, 3 load failed, 4 timed out.
