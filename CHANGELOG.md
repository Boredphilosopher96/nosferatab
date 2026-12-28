# Changelog

## 0.1.0

The first release: a headless browser for agents that build and test web apps. It draws pages as Chromium 161 does and
needs a Mac with an M chip and macOS 15 or later.

```sh
brew install boredphilosopher96/tap/nosferatab
nosferatab doctor
```

- **Agents** drive it over MCP. It answers in few words, and names the element, the rule, and the file and line behind what
  looks wrong.
- **Playwright tests** run as they are: set `executablePath`, or connect over the Chrome DevTools Protocol.
- **Deployments** can be compared page by page, with a report for a pull request.
- **Proof**: screenshots, and videos of a test with a picture of its key moments.
- **Slow pages**: `perf` names the script line that costs the most.
- **Sign-ins**: stored secrets that neither the agent nor the page's scripts see. Try this with made-up passwords first.

**Not there yet:** WebRTC, `MediaRecorder`, Web Audio, streaming video and WebGPU.

**Good to know**

- Apple hasn't checked the program. Homebrew compares its checksum. If you download it with a browser instead, macOS asks
  before it opens it.
- After an upgrade macOS asks once more before the program may read secrets that you stored in the Keychain.
- Our own code is under the MIT license, and parts that follow Chromium are under the LGPL. The whole source is among the
  files below, and `nosferatab licenses` prints all the texts.
