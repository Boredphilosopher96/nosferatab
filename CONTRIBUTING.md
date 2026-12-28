# Contributing

From a clone to a first pull request. Code rules, the same for people and coding agents, are in [AGENTS.md](AGENTS.md).

## Ways to help

- **Report a page that differs from Chromium,** the most useful thing you can do. `nosferatab compare URL
  --reference chromium --out compared` finds the elements; the
  [issue form](https://github.com/Boredphilosopher96/nosferatab/issues/new/choose) asks for the rest.
- **Run your Playwright suite with it,** and report tests that pass in Chromium and fail here.
- **Fix something.** For more than a small fix, open an issue first so nobody does it twice.

Security problems: [SECURITY.md](SECURITY.md).

## Set it up

Needs an Apple silicon Mac with macOS 15+, or x86-64 Linux, with Clang, Rust's cargo and Node 22+. The clone grows to about
1.5 GB.

```sh
tools/install-blood.sh                 # Blood 0.0.23, the compiler, into ~/.local/blood, checksum verified
export PATH="$HOME/.local/blood:$PATH"
native/deps/build.sh                   # V8, Skia, text, crypto and decoders, by checksum
blood pkg fetch                        # dependencies pinned in package.lock
tools/build.sh                         # the program, out/nosferatab
```

Engine packages are pure Blood, so `blood test engine/layout` works without the native libraries.

## Find your way

```mermaid
flowchart LR
  app["app<br/>command line, lanes"] --> agent["agent<br/>MCP, CDP, driver, capture"]
  agent --> engine["engine<br/>DOM, style, layout, paint, scripts"]
  app --> native["native<br/>V8, Skia, text, TLS, sandbox"]
  harness["harness<br/>comparison with Chromium"] -. checks .-> app
  classDef own fill:#dc1f3a,stroke:#dc1f3a,color:#0a0a0a
  class app,agent,engine own
```

Read [docs/architecture.md](docs/architecture.md) before your first engine change; section 4 lists the packages and which
may use which.

## Make a change

1. **See what Chromium does.** It decides, even where a standard disagrees. The version is pinned in
   `harness/chromium.json`.
2. **Write the fixture or test first.** [harness/README.md](harness/README.md) explains fixtures.
3. **Mind the licenses.** Many older Blink files are LGPL: don't port or copy those. For the others, name the file in a
   comment and in `third_party/blink/PORTED.md`.
4. **Check it:**

   ```sh
   blood check && blood lint
   blood test engine/layout             # the package you changed
   tools/build.sh
   node harness/runner/bin/harness.mjs refs    # once: pictures of the pinned Chromium
   node harness/runner/bin/harness.mjs run --browser "$PWD/out/nosferatab" --tolerance-channel 2 \
     --expectations harness/expected/linux-x64.json
   ```

   `harness/out/index.html` shows both pictures side by side and names the wrong elements.
5. **Open a pull request.** Keep it small; say what the problem was and how you checked the fix. The Linux tests it can
   affect run on GitHub, and a maintainer merges it ([docs/merging.md](docs/merging.md)).

A speedup needs a measurement before and after. A new cache also needs a size limit and a staleness rule.

## Licensing

Contributions are [MIT](LICENSE), like the project. Code from elsewhere keeps its license and needs a line in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
