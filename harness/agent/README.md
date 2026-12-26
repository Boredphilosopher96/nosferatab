# What whole tasks cost an agent

Does the same tasks through `nosferatab mcp` and through Playwright's MCP server on Chromium, and compares
what an agent pays: context, calls, time, memory and CPU.

```sh
npm ci --prefix harness/agent
node harness/agent/cost.mjs --browser out/nosferatab             # add --chromium PATH for a browser of your own
node harness/agent/cost.mjs --browser out/nosferatab --only todo --show   # every call and answer
node harness/agent/cost.mjs --browser out/nosferatab --limits           # fails when a task costs more than its limits
```

`tasks.mjs` has the steps, and `pages/` the pages. An agent that doesn't know the page takes the cheapest
sensible path with the tools of each side, and each step checks that the answer shows what it needs.

The task `dashboard` uses the heavy app of `harness/perf/dashboard` with 100,000 rows, and has limits for
context, memory and CPU time. CI checks these on main, with a program from `tools/build.sh`.

Read the numbers with care:

- **Time.** Playwright's server waits about 500 ms after each action for the page to settle, so the ratio
  isn't the speed of the engines. Nosferatab knows when nothing is due any more.
- **Tokens** are counted with `o200k_base`, because Claude's tokenizer isn't public. Pictures count as
  width x height / 750. The tool list is paid once in a conversation, the rest once for each call, and
  all of it is read again with every later call.
- **The steps are written by hand.** They don't show how often a model picks a wrong tool or asks twice.
- Memory is PSS on Linux and physical footprint on macOS, over all processes, the MCP server included.
