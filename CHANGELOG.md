# Changelog

## 1.0.3

Compared with 1.0.2:

- **React mounts sooner.** New elements reach the engine together with their attributes, styles and handlers, and more of the
  small calls that React, testing libraries and overlays make are answered without it.

## 1.0.2

- **Repaired, since 1.0.0:** the first letters typed right after a click could get lost in an app that focuses a field in the next
  animation frame, as tldraw does for its comments. The frame now comes before the first key, as in Chromium.

## 1.0.1

Compared with 1.0.0:

- **Pages with a box that is absolutely placed in a grid area**, or aligned with `safe`, update as quickly as others. One such box
  used to make every layout list the whole page again. A Superset dashboard with a table of thousands of cells loads in 8.9 s
  instead of 9.5.
- **Small React tests:** `createRoot` takes 66 µs instead of 80 (Chromium 49). `addEventListener` with `{ passive }` and the like takes
  a third of the time, as in Chromium.
- **Small calls that React, testing libraries and overlays make all the time** take a tenth to a half of the time: `queueMicrotask`, `getSelection`,
  `window.event`, `closest` and `matches` with a class or an attribute, `createElementNS` for SVG.

## 1.0.0

Compared with 0.1.9:

- **Apps load sooner from the second browser on:** tldraw in 183 ms instead of 392, Excalidraw in 146 instead of 281 (4 cores).
  Their long script files are kept in compiled form. A page with Plotly loads and draws in 165 ms from the third browser on,
  Chromium takes 519.
- **So a run now leaves files behind.** Without a profile it used to leave nothing in your home folder. Now `compiled/` in the
  data folder (`~/.local/share/nosferatab`, on macOS `~/Library/Application Support/nosferatab`) holds the text of noted script
  files until a later browser has them compiled, and at most 64 MB of bytecode for 512 scripts. Only you can read it. Scripts
  inside pages are left out, and browsers with a profile, vault secrets or a copied login neither keep nor use any.
  `NOSFERATAB_COMPILED=0` turns it off, and `nosferatab compile --clear` removes what is there.
- **Drawing apps:** dragging 200 shapes in tldraw takes 398 ms instead of 463, creating them 65 instead of 84.
- **Heavy apps:** Superset's tests take about 7% less time and 20% less memory, Grafana's 8 and 16% (4 cores).
- **Large script files** load sooner on a first visit: a 4 MB bundle that runs fully in 101 ms instead of 185, eight files that
  block the page in 46 instead of 83. **One case is slower than in 0.1.9:** a page that loads a blocking bundle of 4 MB and runs
  less than about 15% of it takes up to 16 ms longer (nothing of it runs: 95 ms instead of 84, Chromium 99).
- Screenshots no longer hang for 30 s when a test has paused a web font with `route`.
- **Charts drawn with React**, such as Recharts with 5,000 points, update in about 15% less time. Looking for a name in a
  long list (`includes`, `indexOf`) takes a fifth less.
- **JPEG pictures** (`canvas.toBlob`, `toDataURL`) are written in a third to a half of the time, with the same bytes.
- **Canvas lines with thousands of points**, as ECharts draws them: a screenshot of 50,000 points
  takes 64 to 79 ms instead of 77 to 100.
- **Plotly** with 10,000 points redraws in less than a third of the time. Resizing its line chart after use takes a fifth less.
- **Editors that watch their own changes**, such as Quill: reading `MutationObserver` records and changing a watched tree
  take about half the time.
- **Animations while a test waits for its own script** (`page.evaluate`) go as fast as the page draws them. Panning a graph in
  Cytoscape and a map in OpenLayers was slower than in Chromium.
- **SVG:** `getBBox` of a group looks only at the shapes that changed. In a drawing of 20,000 shapes it takes 2 ms after a move
  instead of 79.
- **Pages full of endless animations:** each command of a test used to move all of them on. Filling a field next to 25 moving
  elements takes 4 ms instead of 9, pressing a key 3 instead of 10.
- **Apps that place things by themselves** (`transform` on every box, then reading where they are): a quarter less time.

Fixed, now as in Chromium:

- Control+X and at once Control+V in Monaco left the document empty. A page's timers without a delay now run before the key
  after a shortcut.
- Arrow Up and Down in Lexical, ProseMirror and TinyMCE could end one letter beside Chromium's place.
- Arrow Right at the end of a text that ends with a space moved the caret back by one.
- A key right after filling a field waited behind the timers of a busy page. In Chromium it goes first.
- A page and the documents in its frames are drawn at the same moment. They could be up to a frame apart.

## 0.1.9

Compared with 0.1.8:

- **Suites that open a new context for each test** download files that can't have changed only once: those marked `immutable`,
  and scripts, style sheets and fonts with a digest in the name, as webpack and Vite write them. Playwright sees ordinary
  requests. `--no-early-requests` turns it off.
- **Tables of 100,000 rows:** scrolling, hovering and sorting take 10 to 30% less processor time in AG Grid, Ant Design and
  TanStack Table. An agent's session on a dashboard with one needs 750 MB at most instead of 1,090.
- **SVG charts and drawings:** moving the mouse over 5,000 to 10,000 shapes takes a half to a fifth of the time, drawing them
  again a third less. `getBBox` and its kin look only at what changed.
- **Styles set by scripts** (`transform`, colors, `var()`, `display`) take as little as a sixth of the time.
- **Text editors with long documents:** with 500 paragraphs, typing, moving, copying and pasting in Lexical and ProseMirror take
  about a third of the time, in Quill, Slate and TinyMCE 53 to 63%; in a `textarea` with 3,000 lines 15%.
- **Large pages load faster:** striped tables no longer count their rows anew for each cell, elements whose ids no rule names
  share their styles, large style sheets are read in less time, and content that `content-visibility` skips gets no boxes until
  something asks for it.
- **Pages from far away need fewer round trips:** fonts and backgrounds are asked for while a script still loads, `103 Early
  Hints` and `preconnect` count, urgent files go first, and TLS 1.2 connects in one round trip less.
- **Pages with `:has()`, container queries or menus placed by CSS anchors** compute styles and layout only where such a rule can
  change something. One rule like `html:has(.dark)` used to restyle the whole page with each click.
- **Pages with a service worker:** the files that it stores for later no longer hold up what the page asks for now. In
  SvelteKit's test app a click on a link shows the next page after about 60 ms instead of 245.
- **Pictures of whole long pages** take 0.4 s instead of 5.6 (36,000 px, 4 cores), PDFs of them less than half the time.
- **Playwright's traces with snapshots** look only at what changed. A traced test on a long page takes half the time.
- **New for agents:** the tool `script` runs a short script of user actions and reads, with loops and conditions, in one call.
- Tests can set the insets of a phone's notch (`Emulation.setSafeAreaInsetsOverride`).

Fixed, now as in Chromium:

- `load` comes right after the last file it waits for. On a large page `waitForLoadState('networkidle')` could wait forever.
- A faded box with a fixed or absolute one in it, inside of a box that scrolls, stopped the next picture for ever.
- What a page puts off while a key is pressed waits until the next frame. TinyMCE lost text that was cut and pasted quickly.
- A page may read the clipboard while a key pastes, `navigator.clipboard` settles in a later task, and what is copied is read
  after the page's own `copy` listeners.
- Each step of a drag has a frame of its own. In tldraw a right-click drag opened the menu in 2 to 3 of 60 runs.
- A click goes ahead of the timers that its hover started. A menu that opens on hover could come between, and the click hit
  something in it. One of Taiga UI's tests failed in 19 of 30 runs.
- Selectors with an attribute in a namespace (`[*|lang]`) count when it changes, and for elements that are otherwise alike.
- The icons of date and time fields are no requests that a test can see, and a download that Playwright refuses is canceled.

## 0.1.8

- **Faster:** the shortcut for assertions and actions that Playwright repeats works with Playwright 1.50 to 1.66 again. Newer
  versions than 1.63 word their questions in another way, so it had stopped without a sign. A step now goes on 2 to 30 ms
  after the page changed instead of about 120, and the CI suite takes 15% less time with Playwright 1.66.1.
- **Fixed:** an animation that scripts draw could be seconds ahead after a few commands. React Flow's test that interrupts a
  5 s "fit view" and drags a node failed 139 of 150 times because of it, in Chromium never.
- **Fixed:** an event listener that a script added right after drawing on a canvas was lost at times. In tldraw's comments Escape
  did nothing because of it.
- **Fixed:** with Playwright 1.64 and later `toBeInViewport` could end a test with "Assertion error". Two tests of Grafana's
  sharing panel failed that way.
- **Fixed:** a video or sound that the page's Content Security Policy bars was reported twice.
- **Fixed:** a click could come before a timer of the page that is over by then in Chromium. One of tldraw's tests timed out in
  up to 4 of 12 runs because of it.

## 0.1.7

- Copying all computed styles onto 1,200 elements that have them already, by script, takes 0.4 s instead of 2. Chromium takes
  0.6 on the same machine.
- **Fixed on Linux:** text fields and `contenteditable` took a Mac's editing keys. Page Up and Page Down now move the caret,
  Ctrl+Up and Ctrl+Down go by paragraphs, Ctrl+Shift+Backspace deletes the line, Shift+Delete cuts, Shift+Insert pastes,
  Ctrl+Shift+V pastes without formatting, and shortcuts with Meta or Alt do nothing, as in Chromium. 34 of Lexical's 638 tests
  failed because of it.
- **Fixed:** selecting with Shift and an arrow up to the start of a paragraph ends before its first text node, as in Chromium.
  An arrow up or down after a script moved the caret goes on from there. Ctrl+Z brings back one deleted word at a time.

## 0.1.6

- **Fixed:** an element whose animation was over could stay in memory after it left the page. Base UI's test "releases a completed
  animation target while another animation is paused" failed in 8 of 300 runs with 0.1.5, and in none with 0.1.4.
- **Vitest's browser mode**: runs of over 30 s go on skipping the waits of timers until their end. Base UI's 16,354 tests take 10%
  less time on Linux.
- After 5,000 animated elements came and went, 3,000 changes to the page take 180 ms instead of 320.

## 0.1.5

- **Vitest's browser mode**: Base UI's 16,354 tests take 119 s and 650 MB on Linux, 164 s and 1,933 MB in Chromium. On another
  machine they take 102 s, 149 with 0.1.4. A test that waits for a timer goes on at once while the page expects no answer from
  Vitest. Its clock still says that the time passed.
- **Playwright on Linux**: a suite of 27 tests takes 5% less time and 10% less processor time in the browser, and with 8
  workers 8% less memory. On one core it takes 3% less time and 9% less processor time.
- Playwright's `hover` and `click` inside of an `iframe` take 25 ms less, as they did outside of one: the check that an element stands
  still gets its frames without a wait. Four of Base UI's files take 9.1 s instead of 12.7.
- Tab leaves an `iframe` also after a click into another one that is gone since. It came back to the same field in some runs.
- An animation that ends 0.1 ms off through rounding stays ended. One in 137 started again.
- **Vite and Vitest**: the HTTP cache keeps files up to 6.25 MB, as Chromium does in memory. Vite's development build of React DOM is
  5 MB and was sent again for every test file. 114 files of Base UI's tests take 12.9 s on Linux, 19.1 s with 0.1.4 and 16.2 s
  in Chromium.
- Short modules stay compiled for the next `iframe` too, not only those over 16 kB.
- Reading sizes, styles and texts in an `iframe` takes a third to two thirds less time.
- Styles, layout, painting and traces do less work that nobody reads: 14 of Grafana's Playwright tests and the tests of
  react-data-grid take 4% less processor time on Linux. A new color costs no layout,
  and elements that use `inherit` share their styles again.
- **Shorter Playwright runs:** `nosferatab quick -- npx playwright test` starts Playwright's workers ahead of need. On Linux with
  4 workers two tests take 1.9 s instead of 2.5, and a suite of 27 takes 12% less. Long suites gain about half a second.
- `click` on a covered or disabled element, `fill`, `selectOption` and
  `waitFor` go on 2 to 8 ms after the page is ready instead of up to 112.
- A page of 1,000 modules from the cache loads in 58 ms instead of 222, and the program starts and ends in 9 ms instead of 16.
- Playwright's `networkidle` no longer comes before a large app's first request, with two cores or more: a script counts as
  loaded when it is compiled, as in Chromium.
- The first page of an app built with webpack or Rspack is ready sooner: Superset's in 0.95 s, 1.01 with 0.1.4
  and 1.09 in Chromium.

## 0.1.4

- After a pause a frame comes before the timers set later than it, as in Chromium.
- `submit` events of a form in a shadow tree stay in it.
- A number field at 0.3 steps down by 0.1 to 0, not to -5.55e-17. Sliders round tiny steps the same way as Chromium.
- Playwright before 1.47 opens pages: `goto` could wait forever, since the answer came after the news of the page.
- `vi.spyOn` and the like work on methods such as `getAnimations` before their first use.
- React mounts a small tree in 0.34 ms instead of 0.55. `addEventListener`, `performance.now()` and `window.performance`,
  `location` and the like cost less than half.
- Scripts read `document.body` and call `getElementById` up to ten times as fast. Names that `document` doesn't have, which
  Grafana reads by the thousand, no longer slow down with the size of the page.
- Pages opened at the same moment each get a thread of their own, so test files that run side by side don't wait for each other.
- **Vitest's browser mode**: frames come without a wait. The 16,354 tests of Base UI take 135 s on Linux, 230 s with 0.1.3 and
  141 s in Chromium.
- A page that waits for a slow server no longer keeps a processor busy. In a Playwright suite on Linux the browser takes 8% less
  processor time than 0.1.3.
- Timers in an `iframe` no longer come up to 30 ms late after a click or a key.

## 0.1.3

- **Linux on ARM**: a build for ARMv8.2 and later, also through Homebrew.
- **Linux:** `nosferatab compile` saves the compiled scripts. In 0.1.2 it always said "nothing to compile".
- A grid with `content-visibility: auto` can be scrolled before its first frame, as in Chromium. A test that scrolls a data grid it has
  just rendered no longer fails now and then.
- **Containers with a processor limit:** the browser starts only as many threads as the limit allows. Six Grafana pages opened
  together on one processor take 9.7 s instead of 15.0.
- **Strict replay:** recording no longer fails a test that closes its own page.

## 0.1.2

- **Failed calls**: `requests` with `look` shows what was sent, the server's answer, and the code and click behind it, without
  passwords and tokens.
- **Keep a failure**: `mock` with `keep` repeats a real answer without the server, also in the test that `test` writes.
- **Retries and timeouts**: `mock` with `times` fails only so often, and `delay` answers late.
- **Linux:** pages run in a sandbox there too, from Linux 5.9 on.

## 0.1.1

- **Linux:** one file that needs no libraries, with Homebrew or [one `curl` line](https://github.com/Boredphilosopher96/nosferatab/blob/main/docs/getting-started.md#without-homebrew)
  for CI and containers. [Where it runs](https://github.com/Boredphilosopher96/nosferatab/blob/main/README.md#install).
  There is [no sandbox](https://github.com/Boredphilosopher96/nosferatab/blob/main/SECURITY.md) there yet.
- **Popup sign-ins** no longer hang an agent when the login window closes itself.
- **Dialogs**: `accept` in `act` says yes to a `confirm()` or answers a `prompt()`. Every answer names the dialogs that opened.
- **Downloads** are saved to a temporary folder, and the answer has the path.
- **`capture`** waits for apps that draw after `load`. A React app gave an empty picture. `--wait load` keeps the old behaviour.
- **Puppeteer** works: set `executablePath`, or connect to `nosferatab serve`.
- **Lighthouse** and **Chrome DevTools MCP** work. They can't slow the network or the CPU down yet.
- Traces have requests and screenshots, so Chrome DevTools shows them.
- An empty 404 or 500 answer is an empty page, no longer an error.
- Clicks land on SVG that is drawn outside its `svg` element, such as the edges of React Flow, and in the middle of its lines.
- A click right after an app has drawn something with `content-visibility: auto` no longer misses it.
- An `import()` in an `iframe` could wait until something else woke the page, up to half a minute. It starts at once now.
- `DOMDebugger.getEventListeners` works over the Chrome DevTools Protocol.
- `nosferatab recheck` runs the Playwright tests that failed last again, here and in Chromium, and says for each whether your app or
  Nosferatab is at fault.
- Agents can name an element as Playwright does, such as `role=searchbox` or `role=tab[name="Items"]`, or copy a `text: …` line from an
  outline.
- `layout` looks an element up once instead of twice. On a page with 16,000 table cells, finding one by its text takes 42% fewer
  instructions.
- `nosferatab doctor` suggests a command for Claude Code that keeps working after `brew upgrade`. If you added Nosferatab
  with a path that has `Cellar` in it, run `claude mcp remove nosferatab` and `claude mcp add nosferatab -- nosferatab mcp`.

## 0.1.0

The first release: a headless browser for agents that build and test web apps. It draws pages as Chromium 161 does.

```sh
brew install boredphilosopher96/tap/nosferatab
nosferatab doctor
```

- **Agents** drive it over MCP. It answers in few words, and names the element, the rule, and the file and line behind what
  looks wrong. In a React app it also names the component, its file, and why it rendered again.
- **Whole pages**: `check` looks at phone and desktop width, light and dark, in one call, and answers only what is wrong.
- **Apps behind a sign-in**: `session` and `--state` take the headers, cookies and storage of a real login, from "Copy as cURL" or
  Playwright's `storageState`. Agents don't see the values.
- **Servers that fail**: `mock` answers a request, fails it or holds it.
- **Tests from a session**: `test` writes what an agent did as a Playwright test, and `state` gets back to a saved place. That lasts as
  long as its login, and `session` takes a fresh one.
- **Playwright tests** run as they are: set `executablePath`, or connect over the Chrome DevTools Protocol.
- **Deployments** can be compared page by page, with a report for a pull request.
- **Proof**: screenshots, and videos of a test with a picture of its key moments.
- **Slow pages**: `perf` names the script line that costs the most.
- **Sign-ins**: stored secrets that neither the agent nor the page's scripts see. Try this with made-up passwords first.

**Not there yet:** WebRTC, `MediaRecorder`, Web Audio, streaming video and WebGPU. A `<video>` shows only its poster.

**Good to know**

- Apple hasn't checked the program. Homebrew compares its checksum. If you download it with a browser instead, macOS asks
  before it opens it.
- After an upgrade macOS asks once more before the program may read secrets that you stored in the Keychain.
- Our own code is under the MIT license, and parts that follow Chromium are under the LGPL. The whole source is among the
  files below, and `nosferatab licenses` prints all the texts.
