# Getting started

## Install

<!-- INSTALL -->

<!-- check -->
```sh
nosferatab --version
```

## Use it with Claude Code

<!-- check -->
```sh
claude mcp add nosferatab -- nosferatab mcp
```

Start your app and ask, for example: *Open localhost:5173 with nosferatab. Does the filter work, and does
anything look wrong?*

## Use it with other MCP clients

Most take this in their settings:

<!-- check -->
```json
{
  "mcpServers": {
    "nosferatab": { "command": "nosferatab", "args": ["mcp"] }
  }
}
```

If the client can't find `nosferatab`, give the full path, which `command -v nosferatab` prints.

## Use it with your Playwright tests

Let Playwright start it. In `playwright.config.js`:

```js
use: { launchOptions: { executablePath: '/full/path/to/nosferatab' } }
```

Or start it yourself with `nosferatab serve --port 9222`, and connect:

```js
const browser = await chromium.connectOverCDP('http://127.0.0.1:9222');
```

Not supported yet: `page.route`, `waitForResponse`, cookies and `storageState`, downloads, popups, `goBack`,
`setInputFiles`, `selectOption`, extra headers, time zones, phones. `colorScheme: 'dark'` has no effect yet.

## Use it on the command line

Put steps in a file, here `first.json`:

<!-- check -->
```json
{
  "steps": [
    { "tool": "open", "args": { "url": "http://localhost:5173/" } },
    { "tool": "act", "args": { "steps": [{ "do": "fill", "target": "input", "text": "docs" }] }, "expect": "docs" },
    { "tool": "screenshot", "args": { "path": "first.png" } }
  ]
}
```

`nosferatab run first.json` does them. It stops with exit code 1 when a step fails, or when an answer doesn't
contain the text in `expect`.

For one picture of a page:

<!-- check -->
```sh
nosferatab capture http://localhost:5173/ --wait idle --out shots
```

## Examples

All use [one small app](../examples/app).

- [Read and scroll a virtual table](../examples/README.md#read-and-scroll-a-virtual-table)
- [Check a canvas chart](../examples/README.md#check-a-canvas-chart)
- [Compare two versions](../examples/README.md#compare-two-versions)
- [Record a video](../examples/README.md#record-a-video)
- [Find out why something is slow](../examples/README.md#find-out-why-something-is-slow)

## When something looks wrong

**Is it the page or the browser?** `open` and `screenshot` name what Nosferatab doesn't support yet and the page
uses: `may differ from Chromium: …` and `scripts may act differently: …`. If nothing is named, it is probably
the page.

To be sure, compare with an installed Chromium or Chrome:

```sh
nosferatab compare http://localhost:5173/ --reference chromium --out compared
```

It lists the elements that differ and why, and saves both pictures in `compared`.

**Is the page empty?** Look at `logs` and `requests`. If your dev server reports a mistake in the code, its red
window doesn't show here yet, but the failed request does.
