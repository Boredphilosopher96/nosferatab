# Changelog

## 0.1.1

- **Linux:** one file for x86-64 that needs no libraries, with Homebrew or [one `curl` line](https://github.com/Boredphilosopher96/nosferatab/blob/main/docs/getting-started.md#without-homebrew)
  for CI and containers. [Where it runs](https://github.com/Boredphilosopher96/nosferatab/blob/main/docs/getting-started.md#where-it-runs).
  **There is no sandbox on Linux yet**, so open only pages that you trust, such as your own app.
- `nosferatab doctor` suggests a command for Claude Code that keeps working after `brew upgrade`. If you added Nosferatab
  with a path that has `Cellar` in it, run `claude mcp remove nosferatab` and `claude mcp add nosferatab -- nosferatab mcp`.

## 0.1.0

The first release: a headless browser for agents that build and test web apps. It draws pages as Chromium 161 does.
This version runs only on macOS.

```sh
brew install boredphilosopher96/tap/nosferatab
nosferatab doctor
```

- **Agents** drive it over MCP. It answers in few words, and names the element, the rule, and the file and line behind what
  looks wrong. In a React app it also names the component, its file, and why it rendered again.
- **Whole pages**: `check` looks at phone and desktop width, light and dark, in one call, and answers only what is wrong.
- **Apps behind a sign-in**: `session` and `--state` take the headers, cookies and storage of a real login, from "Copy as cURL" or
  Playwright's `storageState`. Agents don't see the values.
- **Servers that fail**: `mock` answers a request, fails it or holds it.
- **Tests from a session**: `test` writes what an agent did as a Playwright test, and `state` gets back to a saved place. That lasts as
  long as its login, and `session` takes a fresh one.
- **Playwright tests** run as they are: set `executablePath`, or connect over the Chrome DevTools Protocol.
- **Deployments** can be compared page by page, with a report for a pull request.
- **Proof**: screenshots, and videos of a test with a picture of its key moments.
- **Slow pages**: `perf` names the script line that costs the most.
- **Sign-ins**: stored secrets that neither the agent nor the page's scripts see. Try this with made-up passwords first.

**Not there yet:** WebRTC, `MediaRecorder`, Web Audio, streaming video and WebGPU. A `<video>` shows only its poster.

**Good to know**

- Apple hasn't checked the program. Homebrew compares its checksum. If you download it with a browser instead, macOS asks
  before it opens it.
- After an upgrade macOS asks once more before the program may read secrets that you stored in the Keychain.
- Our own code is under the MIT license, and parts that follow Chromium are under the LGPL. The whole source is among the
  files below, and `nosferatab licenses` prints all the texts.
