# Rules for contributors

For people and coding agents. Setup is in [CONTRIBUTING.md](CONTRIBUTING.md). Read [docs/architecture.md](docs/architecture.md)
before your first change; section 4 lists the packages and which may use which.

## Who owns what

| Directory | Contents |
|---|---|
| `engine/*` | The engine, one pure-Blood package per directory |
| `agent/*` | How agents drive it: commands, CDP, MCP, capture |
| `native/*` | The only place for C, C++, Objective-C and assembly, with their Blood bindings. Run `native/deps/build.sh` once before using them |
| `app` | The executable: front door, lanes, command line |
| `harness` | Comparison with Chromium: fixtures, references, runner |
| `docs`, repository root | Design and shared configuration |

Stay inside your package. Changing another package's public types means changing `docs/architecture.md` in the same pull
request and saying why.

## Rules

1. **Chromium decides.** Where a spec and Chromium differ, match the Chromium pinned in `harness/chromium.json`. Port
   Blink's algorithm rather than inventing one, and name the Blink file in a comment and in `third_party/blink/PORTED.md`.
   Read that file's license first: many older Blink files are LGPL. Don't port or copy those; write the code from the
   standard and from what Chromium does.
2. **Never guess silently.** An unsupported feature goes into the feature ledger (`nt.base.Ledger`), so a screenshot can
   say what it could not honor.
3. **Lengths are `nt.base.Lu`** in layout and paint. No `f64` for positions.
4. **Ids, not references.** Nodes, boxes and styles are 32-bit ids into columns that one owner holds.
5. **Never hold the page while calling V8.** Take the page, do the work, put it back, then call JavaScript.
6. **Dependencies only point down** the list in the architecture document. Engine packages reach the system only through
   services, so every engine test runs on Linux without V8 or Skia.
7. **Page content is hostile.** `std.SecureMap` for keys from a page. Bound recursion and sizes. `@overflow(wrap)` or `Lu`
   for arithmetic on page data, since an overflow trap ends the context. `std.Unsafe` only in `native/`.
8. **Hot loops do not allocate.** Prove it with `@budget(max_heap_allocs: 0)` on a test wrapper. Assembly only with a
   benchmark that shows the gain.
9. **Don't tie the design to one machine.** Anything that depends on one chip or system (assembly, Metal, VideoToolbox, the
   sandbox, the Keychain, system fonts or folders) sits behind a small interface in one place in `native/`, with a portable
   version beside it and a test that both agree. Choose at build time, so nobody pays for the others. Don't assume page size,
   cache line size or unused address bits. [The list](docs/architecture.md#what-depends-on-the-machine).
10. **A cache is the last resort.** It often hides a slow design. First remove the work, then lay out the data better, then
    SIMD or assembly. A cache stays only with a measurement of what it saves, a size limit, and a staleness rule.
    `docs/performance.md` lists each one with all three.
11. **Name supported systems in one place:** the line under [Install](README.md#install) in the README. The sandbox's state on
    each is in [SECURITY.md](SECURITY.md) only. Docs, help and messages link there, so a new system changes one line.

## Before you open a pull request

Run `blood check && blood lint`, the tests near your change, and the harness fixtures for your area. While fixing, re-run
only what failed. Keep pull requests small.

**CI holds every match with Chromium.** The Linux job fails with a line starting `regressions:` when a check listed in
`harness/expected/linux-x64.json` stops matching. To see why:

```sh
tools/build.sh   # the program we ship, in out/nosferatab
node harness/runner/bin/harness.mjs refs   # once, and after fixtures change
node harness/runner/bin/harness.mjs run --browser "$PWD/out/nosferatab" --tolerance-channel 2 \
  --expectations harness/expected/linux-x64.json
```

`harness/out/index.html` shows both pictures and the wrong elements. When your change makes more match, add
`--update-expectations` and commit the file. Removing a check needs a reason in the pull request.

Blood is pre-alpha: `blood guide` is the authority on syntax. [docs/blood-notes.md](docs/blood-notes.md) lists what we
learned the hard way; add to it.

## CI and merging

**Read [docs/merging.md](docs/merging.md) before you merge anything.** The three rules that matter most: merge only with
`tools/merge.sh`, never push to a branch that isn't yours, and when a macOS run on `main` fails, nothing else merges until
it is fixed.
