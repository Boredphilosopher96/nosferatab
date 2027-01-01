# Changelog

## Unreleased

- **Pages with a service worker**: the files that it stores for later no longer hold up what the page asks for now. In
  SvelteKit's test app a click on a link shows the next page after about 60 ms instead of 245.
- **Pages with `:has()`**: a click or a move of the mouse restyles only what such a rule can touch. One rule like
  `html:has(.dark)` used to restyle the whole page each time.
- **Pages with a menu placed by CSS anchors**: what turns or changes its color no longer lays out the page in every frame.
- **The `load` event** comes right after the last file it waits for, as in Chromium, and not after what the app does next. On a
  large page `waitForLoadState('networkidle')` could wait forever because of it.
- **Pages with container queries**: only elements that ask for the size of a container wait for a layout.
- **Fixed:** the date and time fields' icons are no longer requests that a page's service worker or a test can see.
- **Fixed:** a download that Playwright refuses begins and is canceled, as in Chromium.
- Tests can set the insets of a phone's notch (`Emulation.setSafeAreaInsetsOverride`).
- **Faster:** a new browser context takes files that can't have changed from an earlier one, instead of downloading them for
  every test: those marked `immutable`, and scripts, style sheets and fonts with a digest in the name, as webpack and Vite
  write them. Such a file comes after the data that the page asked for before it, as a download would, but no later than its
  download took. Playwright sees ordinary requests. `--no-early-requests` turns it off.
- **Faster:** `getBBox` and its kin measure only the element asked about, not every SVG of the page, and running SMIL
  animations no longer resolve styles that they replace.
- **Tables and grids of 100,000 rows:** scrolling, hovering and sorting take 10 to 30% less processor time in AG Grid, Ant Design
  and TanStack Table.
- **Charts:** moving the mouse over an SVG chart of 5,000 to 10,000 shapes takes a half to a fifth of the time, and drawing it
  again a third less.
- **Styles set by scripts** (`transform`, colors, `var()`, `display`) take as little as a sixth of the time.
- **Pages with a service worker**: the files that it stores for later no longer hold up what the page asks for now. In
  SvelteKit's test app a click on a link shows the next page after about 60 ms instead of 245.
- **Pages with `:has()`**: a click or a move of the mouse restyles only what such a rule can touch. One rule like
  `html:has(.dark)` used to restyle the whole page each time.
- **Pages with a menu placed by CSS anchors**: what turns or changes its color no longer lays out the page in every frame.
- **The `load` event** comes right after the last file it waits for, as in Chromium, and not after what the app does next. On a
  large page `waitForLoadState('networkidle')` could wait forever because of it.
- **Pages with container queries**: only elements that ask for the size of a container wait for a layout.
- **Fixed:** the date and time fields' icons are no longer requests that a page's service worker or a test can see.
- **Fixed:** a download that Playwright refuses begins and is canceled, as in Chromium.
- Tests can set the insets of a phone's notch (`Emulation.setSafeAreaInsetsOverride`).
- **Faster:** a picture of a whole long page with many links takes 0.4 s instead of 5.6 (36,000 px, 4 cores), and one of what
  shows after scrolling there 12 ms instead of 56. A PDF of that page takes less than half the time.
- **New for agents:** the tool `script` runs a short script of user actions and reads, with loops and conditions, in one call.
- **Faster:** Playwright's traces with snapshots look only at what changed. A traced test on a long page takes half the time
  and CPU, and the snapshots are the same. Known are the scripts of Playwright 1.61 to 1.67; others run as before.
- **Faster:** editors with long documents. With 500 paragraphs, typing, moving, copying and pasting in Lexical and ProseMirror
  take about a third of 0.1.8's time, in Quill, Slate and TinyMCE 53 to 63%; in a `textarea` with 3,000 lines 15%.
- **Fixed:** a page may read the clipboard while a key pastes, as in Chromium. Monaco does.
- **Fixed:** what a page puts off while a key is pressed waits until the next frame, as in Chromium, and not until the keys
  pause. TinyMCE lost the text of a long document when it was cut and pasted quickly.
- **Fixed:** promises of `navigator.clipboard` settle in a later task, as in Chromium.
- **Fixed:** what is copied or cut is read after the page heard of it, as in Chromium. A `copy` listener that changed the
  selection had no effect, and a field that it turned into a password field was copied.
- **Less memory** on pages that make large tables anew: a dashboard with 100,000 rows that an agent works with takes 750 MB at
  most instead of 1,090, and its session 15% less time. V8 let garbage grow to three times what was alive before it
  collected all of it. Now one collection begins beside the page soon after a load, once as much has piled up as was alive.
- **Fixed:** each step of a drag has a frame of its own, as in Chromium. A page that looks at the mouse in frames could miss a
  quick drag. In tldraw a right-click drag then opened the menu in 2 to 3 of 60 runs.
- **Large pages load faster:** striped tables no longer count their rows anew for each cell, elements whose ids no rule names
  share their styles, and large style sheets are read in less time. Content that `content-visibility` skips gets no boxes until
  something asks for it. A button or field no longer makes the page start its styles over for each web font.
- **Pages from far away need fewer round trips:** fonts and backgrounds are asked for while a script still loads, `103 Early
  Hints` and `preconnect` count, urgent files go first, and TLS 1.2 connects in one round trip less.
- **Fixed:** a faded box with a fixed or absolute one in it, inside of a box that scrolls, stopped the next picture for ever.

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
