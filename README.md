<div align="center">

<p><img src="docs/assets/nosferatab.svg" alt="Nosferatab" width="560"></p>

**Better browser for agents.**<br>
**A headless browser that's faster, lighter, and easy on your agent's context.**

[Get started](docs/getting-started.md) · [Examples](examples/README.md) · [Docs](docs/README.md) · [Architecture](docs/architecture.md) · [Contributing](CONTRIBUTING.md)

</div>

<img src="docs/assets/demo.gif" alt="An agent opens an analytics page, sorts and filters its table, hovers the chart and compares it with a new version. The answer names the button whose padding changed, and src/toolbar-v2.css line 22.">

<p align="center"><sub>Real answers from the <a href="examples/README.md">example app</a>, shortened to fit. Nosferatab drew this animation, too.</sub></p>

> [!WARNING]
> **Nosferatab is young and will change a lot.**
> It runs on macOS and Linux: [which versions](docs/getting-started.md#where-it-runs).
> **On Linux there is no sandbox yet:** open only pages that you trust, such as your own app.

## Should you use it?

**Yes, if** you run Playwright tests against your own web app, or have a coding agent check its changes in a browser. Nearly all of Playwright works; point `executablePath` at it.

**No, if** you need scraping, WebRTC, Web Audio, WebGPU, decoded video (a `<video>` shows only its poster), Windows, or a
stable release.

What you get over headless Chromium:

- **A third of the context.** On the same four agent tasks, 1,710 tokens against 5,545 with Playwright's MCP server
  on headless Chrome. [Details](docs/agent-surface.md#what-it-costs-an-agent).
- **Up to twice as fast.** A CI suite in 3.18 s instead of 6.37; Superset's suite gains only 10%. [Details](#performance).
- **A fraction of the memory.** An agent's session peaks at 15 to 19 MB against 166 to 235; Grafana's own tests at 987 MB
  instead of 1,850 on Linux.
- **Reasons, not just pictures.** It names the element that changed, the CSS line that did it, and the React component
  and file that made it.
- **Drawn like Chromium.** 0 of 2,534,400 pixels differ on the example app (Linux); 94.5% of the web platform tests Chromium passes
  pass here. [Details](#how-close-is-it-to-chromium).
- **Honesty.** When a page uses something unsupported, the answer says so instead of guessing.

## What an agent gets back

A 1280x720 screenshot costs an agent about 1,200 tokens and explains nothing; a `layout` answer costs a tenth of that.
These point at the fix. From the [example app](examples/README.md):

`diff` against a baseline, after a CSS change:

```text
button.export e43
  padding-top 6px -> 12px, src/toolbar-v2.css:22 .export
```

`check`, one call at phone and desktop width, light and dark:

```text
2 problems at 390 and 1280 px, light and dark (which look the same)
scrolls sideways:
  button.export e36 reaches x=394 of 390. It is a flex item of div.toolbar that starts from the size of its content. [390 px]
low contrast:
  button.export e36 "Export" 4.0, needs 4.5: #0a0a0a on #dc1f3a, assets/toolbar.css:1 .export
```

`layout` on an element of a production React build:

```text
component Cell (src/Table.tsx:4) in Row in Table in App
written at src/Table.tsx:15
last rendered again because of Row's useState #1: false -> true, with the same props
```

Other [tools](docs/agent-surface.md#commands-for-agents) cover the rest of a debugging loop: `mock` makes an API fail,
hang or return fixed data; `session` reuses a login copied from your own browser; `state` returns to a bug nine clicks
deep in one call; `test` saves what the agent clicked through as a Playwright test; `perf` names the script line that
makes a page slow; `video` records proof for a pull request. `sign_in` logs in with a
[stored secret](docs/sign-ins.md) that neither the agent nor the page's scripts ever see.

## Quick start

```sh
brew install boredphilosopher96/tap/nosferatab
nosferatab doctor localhost:5173       # does it work here, and with your app?
```

In CI and containers, [one `curl` line](docs/getting-started.md#without-homebrew) does it. [Getting started](docs/getting-started.md) has other ways, such as building it yourself, and help when something looks wrong.

**Playwright:** keep your tests, change one line.

```js
// playwright.config.js
export default {
  // What `command -v nosferatab` prints. With Homebrew on a Mac:
  use: { launchOptions: { executablePath: '/opt/homebrew/bin/nosferatab' } },
};
```

**Claude Code**, or [another MCP client](docs/getting-started.md#use-it-with-other-mcp-clients):

```sh
claude mcp add nosferatab -- nosferatab mcp
```

Then ask: *Open localhost:5173 with nosferatab. Does the filter work, and does anything look wrong?*

**Command line and CI:** `capture` (picture, boxes, styles), `run steps.json` (steps with expected answers), `compare A B`
(what a deployment changed, as a report for the pull request), `serve --port 9222` (CDP for Puppeteer and others).
`nosferatab --help` lists all.

## How close is it to Chromium?

<img src="docs/assets/compare.png" alt="The example app drawn by Chromium 161 and by Nosferatab. They look identical.">

Against the pinned Chromium 161, on 27 December 2026:

| Check | Result |
|---|---|
| The example app above, Linux, double resolution | 0 of 2,534,400 pixels differ |
| Boxes and computed styles of all [rendering fixtures](harness/README.md) | All equal |
| Pictures of those fixtures, on Linux | 182 of 192 match; the harness shows what differs in the rest |
| [Web platform tests](https://web-platform-tests.org) that this Chromium passes | 94.5% pass (52,543 of 55,576 files over HTTP) |

CI holds every match, so a change that loses one fails. Web Audio, WebRTC, MediaSource, WebCodecs, WebAuthn and
speculation rules are left out of the web platform tests' count. Check your own page:
`nosferatab compare URL --reference chromium --out compared`.

## Performance

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/benchmark-dark.png">
  <img src="docs/assets/benchmark-light.png" alt="Bar chart of Nosferatab's time and peak memory beside Chromium's. The figures are in docs/performance.md.">
</picture>

These are whole suites, so they include Playwright, the app's server and the app's own JavaScript, which take the same
time in any browser. Your gain depends on how much of your suite is the browser: from half of Chromium's time down to nine
tenths here, where Superset's suite mostly waits on Superset's server.
[All figures](docs/performance.md#figures-in-the-readme), with caveats and how to repeat them.

For agents, four small tasks took 243 to 721 tokens, against 1,028 to 2,314 with Playwright's own MCP server on Chrome.
[How that was measured](docs/agent-surface.md#what-it-costs-an-agent).

## How it works

```mermaid
flowchart LR
  A["Coding agent"] -->|MCP| F
  P["Playwright"] -->|CDP| F
  C["Scripts, CI"] -->|command line| F
  subgraph N["Nosferatab, one process"]
    direction LR
    F["Front door"] --> E
    subgraph E["Our engine, in Blood"]
      direction LR
      H["HTML, DOM"] --> S["Style"] --> L["Layout"] --> D["Paint"]
    end
    E <--> V["V8"]
    E --> K["Skia, HarfBuzz, ICU"]
  end
  K --> O["Pictures, video"]
  E --> R["Answers: what, where, which rule"]
  classDef own fill:#dc1f3a,stroke:#dc1f3a,color:#0a0a0a
  class F,H,S,L,D own
```

Where only the same code gives the same result (JavaScript, glyphs, antialiasing), it uses Chromium's own V8, HarfBuzz,
ICU and Skia. Where standards and Blink's algorithms define the result (parsing, style, layout, paint order), it has its
own engine in [Blood](https://github.com/anomalyco/blood), which is why it can explain what it drew. The time it saves is
what headless Chromium spends on a display nobody watches: waiting for frames, passing them between processes, and
recompressing whole pictures after small changes. [Architecture](docs/architecture.md) weighs the alternatives.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) goes from a clone to a first pull request. The most useful
[issue](https://github.com/Boredphilosopher96/nosferatab/issues/new/choose) is a page that renders differently from
Chromium. Security problems: [SECURITY.md](SECURITY.md).

## License

Nosferatab's own code is [MIT](LICENSE). Parts copied or ported from Chromium keep their terms, and those from older Blink
files stay LGPL. [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) says which, and `nosferatab licenses` prints all texts;
read them before passing a built program on.

Thanks to the people behind [Chromium](https://www.chromium.org), [V8](https://v8.dev), [Skia](https://skia.org),
[HarfBuzz](https://harfbuzz.github.io), [ICU](https://icu.unicode.org), [Playwright](https://playwright.dev),
[web-platform-tests](https://web-platform-tests.org) and [Blood](https://github.com/anomalyco/blood). Nosferatab is an
independent project, not an official Blood project, and not affiliated with any of the others.
