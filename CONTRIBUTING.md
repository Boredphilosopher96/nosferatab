# Contributing

Thanks for helping. This page gets you from a clone to a first pull request. The rules for the code are in
[AGENTS.md](AGENTS.md), and they are the same for people and coding agents.

## Ways to help

- **Report a page that differs from Chromium.** That is the most useful thing you can do. `nosferatab compare URL
  --reference chromium --out compared` finds the elements for you, and the
  [issue form](https://github.com/Boredphilosopher96/nosferatab/issues/new/choose) asks for the rest.
- **Run your own Playwright suite with it,** and tell us which tests pass in Chromium and fail here.
- **Fix something.** For more than a small fix, open an issue first, so that nobody does it twice.

For a security problem, see [SECURITY.md](SECURITY.md) instead.

## Set it up

You need a Mac with an M chip and macOS 15 or later, or Linux on x86-64, with Clang, Rust's cargo and Node 22 or later. About
1.5 GB goes into the clone.

```sh
tools/install-blood.sh                 # Blood 0.0.23, the compiler, into ~/.local/blood, checksum verified
export PATH="$HOME/.local/blood:$PATH"
native/deps/build.sh                   # V8, Skia, text, crypto and decoders, by checksum
blood pkg fetch                        # dependencies pinned in package.lock
tools/build.sh                         # the program, out/nosferatab
```

The engine's packages are pure Blood and don't need the native libraries, so `blood test engine/layout` works
without them.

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

Read [docs/architecture.md](docs/architecture.md) before your first change to the engine. Its section 4 lists the
packages and which may use which.

## Make a change

1. **See what Chromium does.** It decides, also where a standard says otherwise. The version is pinned in
   `harness/chromium.json`.
2. **Write the fixture or test first.** [harness/README.md](harness/README.md) explains fixtures.
3. **Mind the licenses.** Many older files of Blink are under the LGPL. Don't port or copy those. For the others, name the file in
   a comment and in `third_party/blink/PORTED.md`.
4. **Check it:**

   ```sh
   blood check && blood lint
   blood test engine/layout             # the package you changed
   tools/build.sh
   node harness/runner/bin/harness.mjs refs    # once: pictures of the pinned Chromium
   node harness/runner/bin/harness.mjs run --browser "$PWD/out/nosferatab" --tolerance-channel 2 \
     --expectations harness/expected/linux-x64.json
   ```

   `harness/out/index.html` then shows both pictures side by side and names the wrong elements.
5. **Open a pull request.** Keep it small, and say what the problem was and how you checked the fix. The Linux tests
   that it can affect run on GitHub. A maintainer merges it, as [docs/merging.md](docs/merging.md) describes.
   `main` is protected: it changes only through pull requests whose `linux-x64` check is green. For docs that takes a minute.

A change that makes things faster needs a measurement before and after. A new cache needs a size limit and a rule for when an
entry is stale, too.

## Licensing

Your contribution is under the [MIT license](LICENSE), like the project's own code. Code that comes from elsewhere keeps
its license and needs a line in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
