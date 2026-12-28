<div align="center">

<p><img src="docs/assets/nosferatab.svg" alt="Nosferatab" width="560"></p>

**Headless browser for coding agents and Playwright tests. Screenshots show what broke; Nosferatab shows why.**

[Get started](docs/getting-started.md) · [Examples](examples/README.md) · [Docs](docs/README.md) · [Architecture](docs/architecture.md) · [Contributing](CONTRIBUTING.md)

</div>

<img src="docs/assets/demo.gif" alt="An agent opens an analytics page, sorts and filters its table, hovers the chart and compares it with a new version. The answer names the button whose padding changed, and src/toolbar-v2.css line 22.">

<p align="center"><sub>Real answers from the <a href="examples/README.md">example app</a>, shortened to fit. Nosferatab drew this animation, too.</sub></p>

> [!WARNING]
> **Nosferatab is usable, but not released, and will change a lot.**
> There is no download yet, so you build it yourself in about ten minutes. It needs a Mac with an M chip. Linux x86-64 works for development and tests only.

Swap it in for Chromium. It renders like Chromium, runs a CI suite up to 2x faster, and names the element, CSS rule and
React component behind a visual change. Its own engine (HTML, CSS, layout, paint, DOM) is written in
[Blood](https://github.com/anomalyco/blood); JavaScript, glyphs and pixels come from the same V8, HarfBuzz, ICU and Skia
as Chromium.

**Not built for:** scraping or everyday browsing; WebRTC, Web Audio, WebGPU or video playback (a `<video>` shows its
poster); Linux, Windows or Intel Macs outside development; anyone who needs a stable release.

## What an agent reads back

`diff` after a CSS change, instead of a picture to squint at:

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

`layout`, which file made this element, even in a minified React build:

```text
component Cell (src/Table.tsx:4) in Row in Table in App
written at src/Table.tsx:15
last rendered again because of Row's useState #1: false -> true, with the same props
```

More [tools for agents](docs/agent-surface.md#commands-for-agents): `mock` makes an API fail, hang or return fixed data;
`session` reuses a login copied from your browser; `state` returns to a saved spot in one call; `test` saves what the agent
clicked through as a Playwright test; `perf` names the script line that makes a page slow; `video` records an MP4 plus a
contact sheet the agent can read. [Stored secrets](docs/sign-ins.md) let `sign_in` log in without the agent or the page's
scripts seeing the password. When a page uses something unsupported, the answer says so instead of guessing.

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
nosferatab capture http://localhost:5173 --out shot                         # picture, boxes, styles, report
nosferatab run steps.json                                                   # steps, with what each must answer
nosferatab compare https://app.example https://preview.app.example --out check   # what a deployment changed
nosferatab serve --port 9222                                                # Chrome DevTools Protocol server
```

`nosferatab --help` lists all commands.

## How close is it to Chromium?

<img src="docs/assets/compare.png" alt="The example app drawn by Chromium 161 and by Nosferatab. They look identical.">

The [example app](examples/README.md) on Linux at double resolution: 0 of 2,534,400 pixels differ. Across everything, on 27
December 2026, against the pinned Chromium 161:

| Check | Result |
|---|---|
| Boxes and computed styles of all [rendering fixtures](harness/README.md) | All equal |
| Pictures of those fixtures, on Linux | 182 of 192 match; the harness lists what differs in the rest |
| [Web platform tests](https://web-platform-tests.org) that this Chromium passes | 94.5% pass (52,543 of 55,576 files over HTTP) |

CI holds every match, so a change that loses one fails. Web Audio, WebRTC, MediaSource, WebCodecs, WebAuthn and
speculation rules are left out of the web platform tests' count. Check your own page:
`nosferatab compare URL --reference chromium --out compared`.

## Performance

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/benchmark-dark.png">
  <img src="docs/assets/benchmark-light.png" alt="Bar chart of Nosferatab's time and peak memory beside Chromium's. The figures are in docs/performance.md.">
</picture>

Whole tasks, so most include Playwright, the app's server and the app's own JavaScript, which take the same time in any
browser. The gain depends on your suite: from half of Chromium's time to nine tenths of it here. Superset's suite gains
only 10% because it spends most of its time in Superset's server.
[All figures](docs/performance.md#figures-in-the-readme), with caveats and how to repeat them.

Four small agent tasks took 243 to 721 tokens, against 1,028 to 2,314 with Playwright's own MCP server on Chrome.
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

Parsing, style, layout and paint order are defined by standards and Chromium's algorithms, so a rewrite can match them
exactly; owning them is what lets Nosferatab say *which rule* did it. JavaScript, glyphs and antialiasing are defined by
their code, so those are Chromium's own libraries. Time saved is what headless Chromium spends on a display nobody looks
at: waiting for its next frame, passing frames between processes, recompressing the whole picture after a small change.
[Architecture](docs/architecture.md) has the options weighed and their trade-offs.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) takes you from a clone to a first pull request. Pages that render differently from
Chromium are the most useful [issues](https://github.com/Boredphilosopher96/nosferatab/issues/new/choose). Security problems:
[SECURITY.md](SECURITY.md).

## License

Nosferatab's own code is [MIT](LICENSE). Parts copied or ported from Chromium keep their terms, and those from older Blink
files stay LGPL. [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) says which, and `nosferatab licenses` prints all texts;
read them before passing a built program on.

Thanks to the people behind [Chromium](https://www.chromium.org), [V8](https://v8.dev), [Skia](https://skia.org),
[HarfBuzz](https://harfbuzz.github.io), [ICU](https://icu.unicode.org), [Playwright](https://playwright.dev),
[web-platform-tests](https://web-platform-tests.org) and [Blood](https://github.com/anomalyco/blood). Nosferatab is an
independent project, not an official Blood project, and not affiliated with any of the others.
