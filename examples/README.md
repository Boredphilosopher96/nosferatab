# Examples

A small analytics page and what an agent does to test it. Each `.json` file is a list of steps, as the MCP tool `run` takes
them; `expect` is text the answer must contain.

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

It prints every answer and stops at the first failing step. An agent does the same with `run`, or step by step.

## Read and scroll a virtual table

[table.json](table.json). 10,000 rows, only those in sight drawn, so `snapshot` can't find the others. Sort, filter or
scroll, and `act` answers with the rows now there.

## Check a canvas chart

[chart.json](chart.json). A canvas chart is one picture to the browser: hover it and read the tooltip, look with
`screenshot` and a `target`, or read pixels with `evaluate`.

## Compare two versions

[compare.json](compare.json). `screenshot` with a `path` saves a baseline; `diff` compares the page with it. `?v=2` has a
wrong padding, and `diff` names it with file and line:

```text
button.export e43
  padding-top 6px -> 12px, src/toolbar-v2.css:22 .export
```

## Record a video

[video.json](video.json). `video` with a `path` starts recording, without one ends it. The answer includes a picture of the
key moments, since an agent can't watch a video.

## Find out why something is slow

[slow.json](slow.json). At `?slow=1` the filter is slow for two reasons. `perf` names the first by itself. The
second needs a profile: `perf` with `profile`, the slow action, then `perf` again.

## Playwright

[playwright/](playwright) has ordinary tests that also pass in Chromium. Two ways to run them in Nosferatab, same tests:

```sh
npm ci --prefix examples/playwright
cd examples/playwright
BROWSER="$(command -v nosferatab)" npx playwright test          # Playwright starts it

nosferatab serve --port 9222 &
CDP_URL=http://127.0.0.1:9222 npx playwright test               # it is running already
```

[playwright.config.js](playwright/playwright.config.js) has the first, [test.js](playwright/test.js) the second.

## Check them all

```sh
node examples/check.mjs --browser "$(command -v nosferatab)"
```

Starts the page on a free port and runs everything here, plus every docs command marked with a `check` comment.
