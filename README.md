# Nosferatab

A headless browser for coding agents that test web apps. An agent opens a page, clicks through it, and asks why it
looks wrong or why it is slow. It gets short answers: the element, the value, and the line of CSS or script
behind it. It also takes screenshots, compares versions and records videos.

It runs scripts on V8, and does layout and painting with its own engine, written in
[Blood](https://github.com/anomalyco/blood), to look as in Chromium. It is not made for scraping.

**Status: early.** When a page uses something that it doesn't support yet, it says so. Nothing is published: you
build it yourself.

## Install

For Macs with an M chip and macOS 15 or later:

```sh
git clone https://github.com/Boredphilosopher96/nosferatab
nosferatab/tools/install.sh     # builds it, some ten minutes, and says first where everything goes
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

## Work on it

[AGENTS.md](AGENTS.md) has the rules, for people and agents, [docs/architecture.md](docs/architecture.md) the design.
It is for Macs with an M chip. Linux x86-64 is used for development and tests only, and other systems come later.

```sh
tools/install-blood.sh                 # Blood 0.0.23 into ~/.local/blood, checksum verified
export PATH="$HOME/.local/blood:$PATH"
blood pkg fetch                        # dependencies pinned in package.lock
blood check && blood test
tools/build.sh && out/nosferatab --version   # what is shipped: a crash ends one page, not the process
```

MIT licensed. `nosferatab licenses` prints the licenses of what is inside.
