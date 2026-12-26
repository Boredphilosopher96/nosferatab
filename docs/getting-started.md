# Getting started

## Install

You need a Mac with an M chip and macOS 15 or later.

```sh
git clone https://github.com/Boredphilosopher96/nosferatab
nosferatab/tools/install.sh --from-ci
```

This takes the newest program that GitHub built, about 25 MB, with [gh](https://cli.github.com) signed in. Without
`--from-ci` it builds the program on your Mac instead, in a few minutes, and needs `xcode-select --install`
and [Rust](https://rustup.rs). Both put one file, `nosferatab`, into `~/.local/bin`, and nothing else anywhere.
To remove it, delete that file.

At the end it runs `nosferatab doctor`, which says what is wrong and how to fix it. Give it your app's address
to check that too: `nosferatab doctor localhost:5173`. If macOS stops the program, see
[Signing](#signing-on-macos).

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

`nosferatab run first.json` does them. `nosferatab help tools` lists the tools and their arguments. It stops with exit code 1 when a step fails, or when an answer doesn't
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

## Signing on macOS

macOS stops a downloaded program that Apple hasn't checked, when it carries the mark that browsers put on
downloads. Nosferatab isn't signed by a known developer yet. What works, and what it costs:

| Way | Cost | What you trust |
|---|---|---|
| Build it yourself: `tools/install.sh` | A few minutes, Xcode's tools and Rust | The source |
| `tools/install.sh --from-ci` | A minute, and `gh` | GitHub's build of `main`, checked by checksum. `gh` doesn't mark files, so macOS doesn't ask Apple |
| Signed and checked by Apple | An Apple Developer account, 99 US dollars a year. Not done yet | Apple's check, also for a download with a browser |

If you did download it with a browser, macOS lets you allow this one program in System Settings, under Privacy &
Security. Don't switch its checks off.
