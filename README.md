<div align="center">

<img src="docs/assets/logo.svg" width="120" alt="">

<h1>Nosferatab</h1>

**The headless browser for testing web apps, built for coding agents.**<br>
Chromium's pixels without Chromium's machinery, and answers that name the line of CSS.

[![Linux tests](https://img.shields.io/github/check-runs/Boredphilosopher96/nosferatab/main?nameFilter=linux-x64&label=linux%20tests)](https://github.com/Boredphilosopher96/nosferatab/actions/workflows/ci.yml)
[![License: MIT and others](https://img.shields.io/badge/license-MIT%20%2B%20notices-blue)](#license)
[![Platform: macOS 15+, Apple silicon](https://img.shields.io/badge/macOS%2015%2B-Apple%20silicon-black?logo=apple)](docs/getting-started.md)
[![Matches Chromium 161](https://img.shields.io/badge/compared%20with-Chromium%20161-4285F4?logo=googlechrome&logoColor=white)](#how-close-is-it-to-chromium)

[Get started](docs/getting-started.md) · [Examples](examples/README.md) · [Documentation](docs/README.md) · [Architecture](docs/architecture.md) · [Contributing](CONTRIBUTING.md)

<br>

<img src="docs/assets/demo.gif" width="860" alt="An agent opens an analytics page, sorts and filters its table, hovers the chart and compares it with a new version. The answer names the button whose padding changed, and src/toolbar-v2.css line 22.">

<sub>Real answers from the <a href="examples/README.md">example app</a>, shortened to fit. The page is drawn by Nosferatab.</sub>

</div>

> [!NOTE]
> **Usable, not released.** There is no download yet, so you build it yourself in about ten minutes. It needs a Mac with an M chip.
> Linux x86-64 works for development and tests only.

## Why another browser?

**An agent changed some CSS. How does it find out, in well under a second, whether the page still looks right?**

Headless Chromium gives it the right pixels, but through many processes and a compositor made for a person at a
screen, and the answer is a picture without a reason. Browsers made for scraping are quick because they leave out nearly
all rendering, so they can't answer the question at all.

Nosferatab keeps Chromium's *result* and drops its *machinery*. It uses the parts where only the same code gives the same
answer, such as V8 and Skia, and has its own engine for everything between: HTML, CSS, layout, painting and the DOM.
Because it owns that engine, it can say *what* changed, *where*, and *which rule* did it.

## Features

- **Runs your Playwright tests as they are.** Nearly all of Playwright works. Set `executablePath`, or connect over the Chrome DevTools Protocol.
- **Speaks MCP.** Agents get [14 tools](docs/agent-surface.md#commands-for-agents) with short answers, to save tokens: `open`, `act`,
  `snapshot`, `screenshot`, `style`, `layout`, `diff`, `perf` and more.
- **Explains visual changes.** `diff` names the element, the property, and the file and line, not only the region.
- **Compares deployments.** One command checks two addresses page by page and writes a report for your pull request.
- **Handles heavy apps.** Virtual tables, canvas charts and WebGL. Grafana's and Superset's own test suites run on it.
- **Finds out why a page is slow.** `perf` names the script line that costs the most, and what to do about it.
- **Records proof.** Video of a test, with one picture of its key moments, because an agent can't watch a video.
- **Keeps passwords away from agents.** The `sign_in` tool uses [stored secrets](docs/sign-ins.md) without showing them to the agent or
  to the page's scripts. On macOS, pages run in a sandbox.
- **Never guesses silently.** When a page uses something unsupported, the answer says so.

## Quick start

```sh
git clone https://github.com/Boredphilosopher96/nosferatab
nosferatab/tools/install.sh            # builds it, and says first where everything goes
nosferatab doctor localhost:5173       # does it work here, and with your app?
```

You need Xcode's command line tools and [Rust's cargo](https://rustup.rs). [Getting started](docs/getting-started.md) has the
details, other ways to install, and help when something looks wrong.

### With Playwright

Your tests stay the same. Name the program where Chromium's would be:

```js
// playwright.config.js
export default {
  use: { launchOptions: { executablePath: '/full/path/to/nosferatab' } },
};
```

### With a coding agent

```sh
claude mcp add nosferatab -- nosferatab mcp
```

Then ask, for example: *Open localhost:5173 with nosferatab. Does the filter work, and does anything look wrong?*
[Other MCP clients](docs/getting-started.md#use-it-with-other-mcp-clients) work too.

### From the command line

```sh
nosferatab capture http://localhost:5173 --out shot     # picture, boxes, styles and a report
nosferatab run steps.json                               # the steps of a file, with what each must answer
nosferatab compare https://app.example https://preview.app.example --out check    # what a deployment changed
nosferatab serve --port 9222                            # for whatever speaks the Chrome DevTools Protocol
```

`nosferatab --help` lists all commands.

## How close is it to Chromium?

<img src="docs/assets/compare.png" alt="The same dashboard drawn by Chromium 161 and by Nosferatab. They look identical.">

In these two pictures, taken on Linux at 2560x1600, 6 of 4,096,000 pixels differ. This is one page, so here is the whole state,
against the pinned Chromium 161:

| Check | Result |
|---|---|
| Boxes and computed styles of all [rendering fixtures](harness/README.md) | All equal |
| Pictures of those fixtures, on Linux | 182 of 192 match |
| [Web platform tests](https://web-platform-tests.org) that this Chromium passes | 94.5% pass (52,543 of 55,576 files over HTTP) |

Continuous integration holds every match, so a change that loses one fails. Web Audio, WebRTC, MediaSource, WebCodecs, WebAuthn and speculation
rules are left out of the web platform tests' count.

### What is missing

- **No WebRTC, `MediaRecorder`, Web Audio, streaming video or WebGPU.**
- **A `<video>` shows only its poster.** It keeps time and fires all its events, but no picture is decoded.
- **Apple silicon only.** Other chips and systems come later.

`capture` names whatever else a page uses and Nosferatab lacks. To check a page yourself, run
`nosferatab compare URL --reference chromium --out compared`.

## Performance

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/benchmark-dark.svg">
  <img src="docs/assets/benchmark-light.svg" alt="Bar chart of Nosferatab's time and peak memory as a share of Chromium's. The figures are in docs/performance.md.">
</picture>

These are whole workflows, not micro-benchmarks, so they include Playwright, the app's server and the app's own JavaScript, which take
the same time in any browser. That is why the gain depends on your suite: from half of Chromium's time to nine tenths of it here.
[All figures](docs/performance.md#figures-in-the-readme), with their caveats and how to repeat them.

For agents, short answers matter as much. Four small tasks took 243 to 721 tokens, and 1,028 to 2,314 with Playwright's own MCP
server on Chrome. [How that was measured](docs/agent-surface.md#what-it-costs-an-agent).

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
```

The question behind the design was which steps can be written again and still give the identical result. Parsing, style, layout and paint
order can, since standards or Chromium's own algorithms define them. JavaScript, glyphs and antialiasing can't, because there the code *is* the
definition. So the first group is a new engine in [Blood](https://github.com/anomalyco/blood), a young systems language, and the second is the same V8, Skia, HarfBuzz and ICU that Chromium has.

What the new engine leaves out is where the time goes in a headless Chromium: waiting for the next frame of a display that nobody looks at, passing it
between processes, and compressing the whole picture again after a small change.

[Architecture](docs/architecture.md) has the options that were weighed and their trade-offs.

## Contributing

Bug reports, pages that look different from Chromium, and pull requests are welcome.

- [CONTRIBUTING.md](CONTRIBUTING.md) takes you from a clone to a first pull request.
- [Open an issue](https://github.com/Boredphilosopher96/nosferatab/issues/new/choose) for a bug or an idea.
- [SECURITY.md](SECURITY.md) says how to report a security problem in private.

## License

Nosferatab's own code is under the [MIT license](LICENSE). Not everything in it is: some parts are copied or ported from Chromium, and
those from older files of Blink stay under the LGPL. [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) says which, and
`nosferatab licenses` prints all the texts. Read them before you pass a built program on.

Thanks to the people behind [Chromium](https://www.chromium.org), [V8](https://v8.dev), [Skia](https://skia.org),
[HarfBuzz](https://harfbuzz.github.io), [ICU](https://icu.unicode.org), [Playwright](https://playwright.dev),
[web-platform-tests](https://web-platform-tests.org) and [Blood](https://github.com/anomalyco/blood). Nosferatab is an independent project and
isn't affiliated with any of them.
