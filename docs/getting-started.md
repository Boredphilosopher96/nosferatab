# Getting started

## Install

You need a Mac with an M chip and macOS 15 or later.

```sh
xcode-select --install     # Apple's compiler, if you don't have it. Rust's cargo too: https://rustup.rs
git clone https://github.com/Boredphilosopher96/nosferatab
nosferatab/tools/install.sh
```

The script builds the program in the folder you cloned, in some ten minutes the first time, and puts one file,
`nosferatab`, into `~/.local/bin`. `--to DIR` chooses another folder. It says where everything goes before it writes:

- The compiler for [Blood](https://github.com/anomalyco/blood), in which Nosferatab is written, goes into
  `~/.local/blood`, unless you have the right version already.
- About 1.5 GB of libraries and objects goes into the cloned folder. You can delete it afterwards.
- Blood and cargo keep their caches where they always do, in `~/.blood` and `~/.cargo`.

At the end it runs `nosferatab doctor`, which says what is wrong and how to fix it. Give it your app's address to check
that too: `nosferatab doctor localhost:5173`.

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

Nearly all of Playwright works, and [What each tool answers](agent-surface.md) says more about it. Pages have no WebRTC, `MediaRecorder`, Web
Audio, WebGPU or streamed video yet.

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

`nosferatab run first.json` does them, and prints what each one answers. It stops with exit code 1 when a step fails,
or when an answer doesn't contain the text in `expect`. `nosferatab help tools` lists the tools and their arguments.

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

**Is the page empty?** Look at `logs` and `requests`.

**Can it not read a file?** On macOS it runs in a sandbox, which opens only the working folder and temporary
folders. `--files DIR` opens one more.

## Signing on macOS

A program that you build yourself starts without questions, since macOS asks only about files that a browser marked
as downloaded. To give a built program to others, `tools/release.sh` packs it into `out/archive`, and
`tools/install.sh --archive FILE` installs that. What each way costs:

| Way | Cost | What you trust |
|---|---|---|
| Build it yourself: `tools/install.sh` | Ten minutes, Xcode's tools and Rust | The source |
| `tools/install.sh --from-ci` | A minute, and [gh](https://cli.github.com), signed in. Works only if someone started the workflow "release build" in the last 30 days | GitHub's build of `main`, checked by checksum. `gh` doesn't mark files, so macOS doesn't ask Apple |
| Signed and checked by Apple | An Apple Developer account, 99 US dollars a year. Not done yet | Apple's check, also for a download with a browser |

If you did download it with a browser, macOS lets you allow this one program in System Settings, under Privacy &
Security. Don't switch its checks off.

## Licenses

Nosferatab's own code is under the MIT license. Some parts are not, among them Blink's default style sheets and code
that translates files of Blink, which are under the LGPL. `nosferatab licenses` prints all the texts and lists those
files. Read it before you pass a built program on.
