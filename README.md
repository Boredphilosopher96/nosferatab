# Nosferatab

A headless browser for coding agents that test web apps. An agent opens a page, clicks through it, and asks why it
looks wrong or why it is slow. It gets short answers: the element, the value, and the line of CSS or script
behind it. It also takes screenshots, compares versions and records videos.

It runs scripts on V8, and does layout and painting with its own engine, written in
[Blood](https://github.com/anomalyco/blood), to look as in Chromium. It is not made for scraping.

**Status: early.** It names what it doesn't support yet and a page uses.

## Install

For Macs with an M chip and macOS 15 or later:

```sh
git clone https://github.com/Boredphilosopher96/nosferatab
nosferatab/tools/install.sh --from-ci     # needs gh, signed in; without --from-ci it builds here
```

## Use

Give it to Claude Code, start your app, and ask for a test:

<!-- check -->
```sh
claude mcp add nosferatab -- nosferatab mcp
```

> Open localhost:5173 with nosferatab. Does the filter work, and does anything look wrong?

Or without an agent:

<!-- check -->
```sh
nosferatab doctor http://localhost:5173/                             # does it work, and with this page?
nosferatab capture http://localhost:5173/ --wait idle --out shots    # one picture
nosferatab run examples/table.json                                   # many steps
```

- [Getting started](docs/getting-started.md): other agents, Playwright, signing, and what to do when something
  looks wrong
- [Examples](examples/README.md): a virtual table, a canvas chart, two versions compared, a video, a slow page
- [What each tool answers](docs/agent-surface.md)
- [Passwords and sign-ins](docs/sign-ins.md)
- To work on it: [AGENTS.md](AGENTS.md) and [the architecture](docs/architecture.md)

MIT licensed. `nosferatab licenses` prints the licenses of what is inside.
