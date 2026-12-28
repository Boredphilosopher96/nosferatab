<div align="center">

<p><img src="docs/assets/nosferatab.svg" alt="Nosferatab" width="560"></p>

**Better browser for agents.**<br>
A headless browser that's lighter, easy on your agent's context, and faster.

[Get started](docs/getting-started.md) · [Tools for agents](docs/agent-surface.md) · [Performance](docs/performance.md) · [Docs](docs/README.md)

</div>

<img src="docs/assets/readme.gif" width="100%" alt="Memory: Chromium 166 to 235 MB, Nosferatab 15 to 19 MB. Context: Playwright MCP 5,545 tokens, Nosferatab 1,710. Speed: Chromium 6.37 s, Nosferatab 3.18 s.">

## Install

```sh
brew install boredphilosopher96/tap/nosferatab
```

Apple silicon Macs with macOS 15 or later, and [Linux on x86-64](docs/getting-started.md#where-it-runs). In CI and containers,
[one `curl` line](docs/getting-started.md#without-homebrew) does it. `nosferatab doctor` checks the rest.

**On Linux there is no sandbox yet:** open only pages that you trust, such as your own app.

**For your agent:**

```sh
claude mcp add nosferatab -- nosferatab mcp
```

Then ask: *Open localhost:5173 with nosferatab. Does anything look wrong?* [Other MCP clients](docs/getting-started.md#use-it-with-other-mcp-clients).

**For Playwright:**

```js
use: { launchOptions: { executablePath: '/opt/homebrew/bin/nosferatab' } }
```

That is Homebrew's place on a Mac. Elsewhere take what `command -v nosferatab` prints. Nearly all of Playwright works.

## Why

| | Chromium | Nosferatab |
|---|---:|---:|
| **Memory**, an agent session | 166–235 MB | **15–19 MB**\* |
| Memory, Vite dev loop | 196 MB | 81 MB\* |
| Memory, Grafana's own tests | 1,994 MB | 900 MB\* |
| **Context**, same four agent tasks (vs Playwright MCP) | 5,545 tokens | **1,710 tokens**\* |
| **Speed**, a Playwright CI suite | 6.37 s | **3.18 s**\* |
| Speed, Grafana's own tests | 43.7 s | 34.7 s\* |
| Speed, Superset's own tests | 423 s | 379 s\*\* |

## Drawn like Chromium

<img src="docs/assets/compare.png" alt="The example app drawn by Chromium 161 and by Nosferatab. They look identical.">

0 of 2,534,400 pixels differ on the example app.\* It passes 94.5% of the web platform tests Chromium passes.\*\*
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

Scraping, everyday browsing, WebRTC, Web Audio, WebGPU, decoded video, Windows or Intel Macs.

## We ran these. Check them yourself.

\* M1 Max, 32 GB. \*\* Linux x86-64, 4 cores. All against Chromium 161; context against Playwright's MCP server on the
same four agent tasks. The CI suite is our sample app; Grafana and Superset run their own Playwright tests.
[Every figure, and how to rerun it](docs/performance.md#figures-in-the-readme).

## More

[Architecture](docs/architecture.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)

Nosferatab's own code is [MIT](LICENSE). Parts ported from Chromium keep their terms, and some stay LGPL:
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). An independent project, not affiliated with Blood, Chromium or Playwright.
