# Examples

A small analytics page, and what an agent does to test it. Each `.json` file is a list of steps, the same
that the MCP tool `run` takes. `expect` is text that the answer must contain.

Start the page and leave it running:

```sh
npm ci --prefix examples/app
npm run dev --prefix examples/app
```

Then do the steps of a file:

<!-- check -->
```sh
nosferatab run examples/table.json
```

It prints every answer, and stops at the first step that fails. An agent does the same with the tool `run`,
or step by step.

## Read and scroll a virtual table

[table.json](table.json). The table has 10,000 rows and draws only those in sight, so `snapshot` can't find
the others. Sort, filter or scroll, and the answer of `act` shows the rows that are there now.

## Check a canvas chart

[chart.json](chart.json). A chart is one picture to the browser. So hover it and read the tooltip, look at
it with `screenshot` and a `target`, or read its pixels with `evaluate`.

## Compare two versions

[compare.json](compare.json). `screenshot` with a `path` saves a baseline, and `diff` compares the page with
it. The page at `?v=2` has a wrong padding, and `diff` names it with its file and line:

```text
button.export e43
  padding-top 6px -> 12px, src/toolbar-v2.css:22 .export
```

## Record a video

[video.json](video.json). `video` with a `path` starts the recording, and without one ends it. The answer has a
picture of the key moments, because an agent can't watch a video.

## Find out why something is slow

[slow.json](slow.json). At `?slow=1` the filter is slow for two reasons. `perf` names the first by itself. The
second needs a profile: `perf` with `profile`, the slow action, then `perf` again.

## Playwright

[playwright/](playwright) has ordinary tests, which also pass in Chromium. There are two ways to run them in
Nosferatab, and the tests are the same:

```sh
npm ci --prefix examples/playwright
cd examples/playwright
BROWSER="$(command -v nosferatab)" npx playwright test          # Playwright starts it

nosferatab serve --port 9222 &
CDP_URL=http://127.0.0.1:9222 npx playwright test               # it is running already
```

[playwright.config.js](playwright/playwright.config.js) has the first way, and [test.js](playwright/test.js) the
second.

## Check them all

```sh
node examples/check.mjs --browser "$(command -v nosferatab)"
```

This starts the page on a free port and runs everything here, and the commands in the docs that are marked
with a `check` comment.
