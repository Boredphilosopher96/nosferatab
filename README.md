# Nosferatab

A headless browser for coding agents that test web apps end to end. It runs pages on V8, lays them
out and paints them with its own engine written in [Blood](https://github.com/anomalyco/blood), and
answers questions about style, layout, console, network and performance quickly.

It renders what Chromium renders, pixel by pixel wherever it can. It is not built for scraping.

**Status: usable, not released.** You build it yourself. It runs Playwright suites, serves agents over MCP and
compares deployments.

- Target: Apple silicon Macs, macOS 15 or later. Linux x86-64 is used for development and tests only. Other chips and systems come later.
- First steps, other agents, signing, and what to do when something looks wrong: [docs/getting-started.md](docs/getting-started.md)
- Examples with a small React app: [examples/README.md](examples/README.md)
- What agents and scripts can do with it: [docs/agent-surface.md](docs/agent-surface.md)
- Design: [docs/architecture.md](docs/architecture.md), speed and memory: [docs/performance.md](docs/performance.md)
- Sign-ins, profiles and the sandbox: [docs/sign-ins.md](docs/sign-ins.md)
- Contributing, for people and agents: [AGENTS.md](AGENTS.md)

## Install it

```sh
git clone https://github.com/Boredphilosopher96/nosferatab
nosferatab/tools/install.sh            # builds it, some ten minutes, and says first where everything goes
nosferatab doctor localhost:5173       # does it work here, and with your app?
```

Or build it step by step, to work on it:

```sh
tools/install-blood.sh                 # Blood 0.0.23 into ~/.local/blood, checksum verified
export PATH="$HOME/.local/blood:$PATH"
native/deps/build.sh                   # V8, Skia, text, crypto and decoders, by checksum
blood pkg fetch                        # dependencies pinned in package.lock
tools/build.sh                         # the program, out/nosferatab
```

## Use it

**With Playwright**, without a change to the tests: name the program where Chromium's would be.

```js
// playwright.config.js
use: { launchOptions: { executablePath: '/path/to/nosferatab' } }
```

**With an agent**, over the Model Context Protocol:

```sh
claude mcp add nosferatab -- /path/to/nosferatab mcp
```

**From the command line:**

```sh
nosferatab capture http://localhost:5173 --out shot        # picture, boxes, styles and a report
nosferatab run examples/table.json                         # the steps of a file, with what each must answer
nosferatab compare https://app.example https://preview.app.example --out check   # what a deployment changed
nosferatab serve --port 9222                               # for whatever speaks Chrome's DevTools Protocol
nosferatab --help                                          # all commands
```

## How close, how fast

Against the pinned Chromium 161, on 27 December 2026:

| | Chromium | Nosferatab |
|---|---|---|
| A Playwright suite as CI runs it, 4 workers, all tests pass (M1 Max) | 6.5 s | 3.2 s |
| The same with two tests that fail and are tried again | 8.2 s | 4.7 s |
| Peak memory while an app is developed with Vite (M1 Max) | 196 to 208 MB | 81 to 82 MB |
| Export a chart of 2,000 elements as a picture (M1 Max) | 1.27 s | 0.83 s |
| Superset's own 126 Playwright tests (Linux): time, peak memory | 423 s, 1,411 MB | 379 s, 976 MB |
| 34 of Grafana's own Playwright tests (Linux): time, peak memory | 151 s, 1,850 MB | 90 s, 987 MB |

Of the web platform tests that this Chromium passes and that we count, 94.5% pass here (52,543 of 55,576 files over HTTP).
Never counted: Web Audio, WebRTC, MediaSource, WebCodecs, WebAuthn and speculation rules.

**What is missing:** WebRTC, `MediaRecorder`, Web Audio, streaming video and WebGPU. A `<video>` plays by the clock with all
its events, but shows its poster and no picture. Whatever else a page uses and we lack is named in the report of `capture`.

MIT licensed, but for the parts of others, some of them under the LGPL. The
[notices](THIRD-PARTY-NOTICES.md) say what is copied, ported or linked, and `nosferatab licenses` prints all the texts.
