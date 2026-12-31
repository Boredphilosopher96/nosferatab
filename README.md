<div align="center">

<p><img src="docs/assets/nosferatab.svg" alt="Nosferatab" width="560"></p>

**Better browser for agents.**<br>
A headless browser that's lighter, easy on your agent's context, and faster.

[Get started](docs/getting-started.md) · [Tools for agents](docs/agent-surface.md) · [Performance](docs/performance.md) · [Docs](docs/README.md)

</div>

<img src="docs/assets/readme.gif" width="100%" alt="Memory: Chromium 294 to 362 MB, Nosferatab 47 to 55 MB. Context: Playwright MCP 5,545 tokens, Nosferatab 1,716. Speed: Chromium 10.6 s, Nosferatab 6.0 s.">

## Install

```sh
brew install boredphilosopher96/tap/nosferatab
```

Apple silicon Macs with macOS 15 or later, and Linux on x86-64 or ARM64 with glibc 2.31 or later. `nosferatab doctor` checks the rest.
[Without Homebrew](docs/getting-started.md#without-homebrew), such as in CI.

**For your agent:**

```sh
claude mcp add nosferatab -- nosferatab mcp
```

Then ask: *Open localhost:5173 with nosferatab. Does anything look wrong?* [Other MCP clients](docs/getting-started.md#use-it-with-other-mcp-clients).

**For Playwright:**

```js
use: { launchOptions: { executablePath: '/path/to/nosferatab' } }  // nosferatab doctor prints this line
```

Nearly all of Playwright works.

## Why

| | Chromium | Nosferatab |
|---|---:|---:|
| **Memory**, an agent session | 294–362 MB | **47–55 MB** |
| Memory, Vite dev loop | 336 MB | 142 MB |
| Memory, Grafana's own tests | 1,922 MB | 984 MB |
| Memory, Base UI's own tests | 1,844 MB | 648 MB |
| **Context**, same four agent tasks (vs Playwright MCP) | 5,545 tokens | **1,716 tokens** |
| **Speed**, a Playwright CI suite | 10.6 s | **6.0 s** |
| Speed, the same on one CPU | 23.4 s | 9.3 s |
| Speed, Grafana's own tests | 147 s | 71 s |
| Speed, React Flow's own tests | 68 s | 27 s |
| Speed, Base UI's own tests | 172 s | 111 s |
| Speed, Superset's own tests | 445 s | 396 s |

## Drawn like Chromium

<img src="docs/assets/compare.png" alt="The example app drawn by Chromium 161 and by Nosferatab. They look identical.">

0 of 2,534,400 pixels differ on the example app. It passes 94.5% of the web platform tests Chromium passes.
Check your own page: `nosferatab compare URL --reference chromium`.

## What your agent gets

- **Find the cause.** What covers or clips an element, the CSS line, the React component.
- **Every view.** Phone, desktop, light, dark. One call, only the problems.
- **What changed.** Changed pixels, traced to the CSS line.
- **Log in once.** Hand over your login as a file. The agent never sees the values.
- **Leave a test.** The session becomes a Playwright test.
- **Why it's slow.** The cause, down to why React rendered again.

[All tools](docs/agent-surface.md#commands-for-agents).

## Not for

Scraping, everyday browsing, WebRTC, Web Audio, WebGPU or decoded video.

## We ran these. Check them yourself.

Nosferatab 0.1.6 and Chromium 161, in turn on one machine: Linux x86-64, 4 cores. The middle of 3 to 10 runs; memory is
the browser's peak. Context is counted against Playwright's MCP server on the same four agent tasks. The CI suite is our
sample app; the others run their own tests.
[Every figure, and how to rerun it](docs/performance.md#figures-in-the-readme).

## More

[Architecture](docs/architecture.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)

Nosferatab's own code is [MIT](LICENSE). Parts ported from Chromium keep their terms, and some stay LGPL:
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). An independent project, not affiliated with Blood, Chromium or Playwright.
