# Nosferatab

A headless browser for coding agents that test web apps end to end. It runs pages on V8, lays them
out and paints them with its own engine written in [Blood](https://github.com/anomalyco/blood), and
answers questions about style, layout, console, network and performance quickly.

It aims to render what Chromium renders. It is not built for scraping.

**Status: early development.** Only `nosferatab --version` works today.

- Target: Apple silicon Macs, macOS 15 or later. Linux x86-64 is used for development and tests only. Other chips and systems come later.
- Design: [docs/architecture.md](docs/architecture.md)
- Build order: [docs/work-packages.md](docs/work-packages.md)
- Contributing, for people and agents: [AGENTS.md](AGENTS.md)

```sh
tools/install-blood.sh                 # Blood 0.0.23 into ~/.local/blood, checksum verified
export PATH="$HOME/.local/blood:$PATH"
blood pkg fetch                        # dependencies pinned in package.lock
blood check && blood test
tools/build.sh && out/nosferatab --version   # what is shipped: a crash ends one page, not the process
```

MIT licensed.
