# Documentation

## Use it

| | |
|---|---|
| [Getting started](getting-started.md) | Install it, connect Playwright or an agent, first steps, and what to do when something looks wrong |
| [Examples](../examples/README.md) | A small React app and what an agent does to test it: virtual table, canvas chart, comparing versions, video, slow code |
| [Agent surface](agent-surface.md) | Every tool and what it answers, Playwright, DevTools, recordings, passkeys, cameras, waiting |
| [Sign-ins, secrets and the sandbox](sign-ins.md) | Testing behind a login without giving the agent a password, profiles, what a hostile page can reach |
| [Affected tests](affected-tests.md) | Which Playwright tests a change can affect, why that is right, and what it can't see |
| [Strict replay](strict-replay.md) | Run a test again with the server's recorded answers, when that is right, and what never gets into the file |
| [Compiled scripts](compiled-scripts.md) | Keep compiled bytecode between runs, for suites that open the same app many times |

## Understand it

Each of these starts with the problem and then follows the design to its trade-offs.

| | |
|---|---|
| [Architecture](architecture.md) | Why it is a new engine with Chromium's libraries, the packages, threads, memory, and the boundary to C |
| [Performance](performance.md) | Where the time and memory go, the goals, the caches and what each one saves, all measured figures |
| [Warm starts](warm-starts.md) | A design that isn't built: starting each test from an app that is already open |

## Work on it

| | |
|---|---|
| [Contributing](../CONTRIBUTING.md) | Setup and your first change |
| [Rules for contributors](../AGENTS.md) | The rules for code, for people and coding agents |
| [CI and merging](merging.md) | Merge trains, the queue, and what must be green |
| [Rendering harness](../harness/README.md) | How every match with Chromium is checked and kept |
| [Performance comparison](../harness/perf/README.md) | The benchmarks and what makes them fair |
| [Blood notes](blood-notes.md) | What we learned about the language the hard way |
