# Getting started

## Where it runs

| | Needs | Sandbox |
|---|---|---|
| macOS | Apple silicon, macOS 15 or later | Yes |
| Linux | x86-64 from about 2013 on (AVX2), glibc 2.31 or later: Ubuntu 20.04, Debian 11, Red Hat 9, Amazon Linux 2023 | Not yet: open only pages that you trust, such as your own app |

Not yet: Linux on ARM, Alpine, Intel Macs, Windows.

## Install

```sh
brew install boredphilosopher96/tap/nosferatab
nosferatab doctor
```

`brew upgrade nosferatab` gets a newer one. `nosferatab doctor` says what is wrong and how to fix it. Give it your app's
address to check that too: `nosferatab doctor localhost:5173`.

<!-- check -->
```sh
nosferatab --version
```

### Without Homebrew

For Linux, such as CI and containers. It is one file and needs no libraries:

```sh
curl -fsSL https://github.com/Boredphilosopher96/nosferatab/releases/latest/download/nosferatab-linux-x64.tar.gz |
  sudo tar xz -C /usr/local/bin --strip-components=1 --wildcards '*/nosferatab'
nosferatab doctor
```

Small containers often have no fonts and no certificates for HTTPS:

```sh
apt-get install -y fonts-liberation fonts-noto-color-emoji ca-certificates
```

### Or build it yourself

```sh
# Needs Clang (on a Mac: xcode-select --install, on Linux also lld) and Rust's cargo: https://rustup.rs
git clone https://github.com/Boredphilosopher96/nosferatab
nosferatab/tools/install.sh
```

The script builds in the cloned folder, about ten minutes the first time, and puts one file, `nosferatab`, into
`~/.local/bin` (`--to DIR` for another). Before writing, it says where everything goes:

- The [Blood](https://github.com/anomalyco/blood) compiler goes into `~/.local/blood`, unless the right version is there.
- About 1.5 GB of libraries and objects stay in the cloned folder; delete it afterwards if you like.
- Blood and cargo keep their caches in `~/.blood` and `~/.cargo`.

At the end it runs `nosferatab doctor`.

## Use it with Claude Code

<!-- check -->
```sh
claude mcp add nosferatab -- nosferatab mcp
```

Start your app and ask, for example: *Open localhost:5173 with nosferatab. Does the filter work, and does anything look
wrong?*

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

If the client can't find `nosferatab`, give the full path from `command -v nosferatab`.

## Use it with your Playwright tests

Let Playwright start it. In `playwright.config.js`:

```js
use: { launchOptions: { executablePath: '/opt/homebrew/bin/nosferatab' } }
```

That is Homebrew's place on a Mac. Elsewhere take what `command -v nosferatab` prints, such as `/usr/local/bin/nosferatab`.

Or start `nosferatab serve --port 9222` yourself and connect:

```js
const browser = await chromium.connectOverCDP('http://127.0.0.1:9222');
```

Nearly all of Playwright works; [the agent surface](agent-surface.md#playwright) has details. Pages have no WebRTC,
`MediaRecorder`, Web Audio, WebGPU or streamed video.

### Is it your app or Nosferatab?

When tests fail, run this next, with the command that ran them if it isn't `npx playwright test`:

```sh
nosferatab recheck -- npx playwright test --project=desktop
```

It runs only the failed tests again, first here, then in Chromium, and names each as Nosferatab's fault, your app's or test's, or flaky. Your configuration
stays as it is. It takes the Chromium that Playwright has downloaded (`npx playwright install --only-shell chromium`), an installed Chrome, or
`--chromium PATH`. For other test runners, `NOSFERATAB_CHROMIUM=/path/to/chrome npm test` starts that browser wherever Nosferatab would start.

## Use a login that you already have

Copy it from your own browser. In DevTools, under Network, right-click a request to your app and choose "Copy as cURL (bash)". Put that into a file,
or take a `storageState` file from Playwright, and start the browser with it:

```sh
nosferatab mcp --state login.txt        # `run` and `compare` take it too
```

Agents never see the values, and headers go only to the site that they were copied from. Whoever has the file is signed in as you, so keep it out of your
repository. An agent can also do this itself with the tool `session`. In Playwright, `extraHTTPHeaders`, `storageState` and `addCookies` work as usual.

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

`nosferatab run first.json` runs them and prints each answer. It exits 1 when a step fails or an answer lacks the `expect`
text. `nosferatab help tools` lists tools and arguments.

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

**Page or browser?** `open` and `screenshot` name what the page uses that Nosferatab doesn't support yet:
`may differ from Chromium: …` and `scripts may act differently: …`. If nothing is named, it is probably the page. To be
sure, compare with an installed Chromium or Chrome:

```sh
nosferatab compare http://localhost:5173/ --reference chromium --out compared
```

It lists the elements that differ and why, and saves both pictures in `compared`.

**Empty page?** Look at `logs` and `requests`.

**Can't read a file?** On macOS the sandbox opens only the working folder and temporary folders; `--files DIR` opens one
more.

## Signing on macOS

macOS asks Apple only about files that a browser marked as downloaded. Homebrew doesn't mark what a formula downloads, and
a build of your own isn't marked either. To give a build to others, `tools/release.sh` packs it into `out/archive` and
`tools/install.sh --archive FILE` installs it. What each way costs:

| Way | Cost | What you trust |
|---|---|---|
| `brew install boredphilosopher96/tap/nosferatab` | A minute | The program in the release, checked by checksum |
| Build it yourself: `tools/install.sh` | Ten minutes, Clang and Rust | The source |
| `tools/install.sh --from-ci` | A minute, and [gh](https://cli.github.com), signed in. Works only if someone started the workflow "release build" in the last 30 days | GitHub's build of `main`, checked by checksum |
| Signed and checked by Apple | An Apple Developer account, 99 US dollars a year. Not done yet | Apple's check, also for a download with a browser |

After an upgrade, macOS asks once more before the program may read secrets you stored in the Keychain, because its
signature has no name.

If you downloaded it with a browser, allow this one program in System Settings, Privacy & Security. Don't switch the
checks off.

## Licenses

Nosferatab's own code is MIT. Some parts are not, among them Blink's default style sheets and code translated from Blink
files, which are LGPL. `nosferatab licenses` prints all texts and lists those files; read it before passing a build on.
