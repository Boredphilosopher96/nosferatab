# What whole tasks cost an agent

Runs the same tasks through `nosferatab mcp` and Playwright's MCP server on Chromium, and compares what an agent pays:
context, calls, time, memory and CPU.

```sh
npm ci --prefix harness/agent
node harness/agent/cost.mjs --browser out/nosferatab             # add --chromium PATH for a browser of your own
node harness/agent/cost.mjs --browser out/nosferatab --only todo --show   # every call and answer
node harness/agent/cost.mjs --browser out/nosferatab --limits           # fails when a task costs more than its limits
```

`tasks.mjs` has the steps, `pages/` the pages. Each side takes the cheapest sensible path an agent new to the page would,
and each step checks the answer shows what it needs.

`dashboard` uses `harness/perf/dashboard`'s heavy app with 100,000 rows and has limits for context, memory and CPU time,
which CI checks on main with a program from `tools/build.sh`.

Caveats:

- **Time.** Playwright's server waits about 500 ms after each action for the page to settle, so the ratio isn't engine
  speed. Nosferatab knows when nothing more is due.
- **Tokens** use `o200k_base`, since Claude's tokenizer isn't public. Pictures count as width x height / 750. The tool list
  is paid once per conversation, the rest once per call, and everything is reread with each later call.
- **Steps are hand-written,** so they don't show how often a model picks a wrong tool or asks twice.
- Memory is PSS on Linux and physical footprint on macOS, over all processes, the MCP server included.
