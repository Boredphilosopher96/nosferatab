# Rules for contributors

For people and coding agents alike. New here? [CONTRIBUTING.md](CONTRIBUTING.md) has the short version and the setup.

Read [docs/architecture.md](docs/architecture.md) before your first change. Its section 4 lists the packages.

## Who owns what

| Directory | Contents |
|---|---|
| `engine/*` | The browser engine, one Blood package per directory, all pure Blood |
| `agent/*` | How agents drive it: commands, CDP, MCP, capture |
| `native/*` | The only place for C, C++, Objective-C and assembly, with their Blood bindings. Run `native/deps/build.sh` once before testing or building a package that needs them |
| `app` | The executable: front door, lanes, command line |
| `harness` | Comparison with Chromium: fixtures, references, runner |
| `docs`, repository root | Design and shared configuration |

Work inside your package's directory. To change another package's public types, change
`docs/architecture.md` in the same pull request and say why in its description.

## Rules

1. **Chromium decides.** Where a spec and Chromium differ, match the Chromium version pinned in
   `harness/chromium.json`. Port Blink's algorithm instead of inventing one, and name the Blink file
   in a comment and in `third_party/blink/PORTED.md`. Read the license at the top of that file first. Many of
   Blink's older files are under the LGPL: don't port or copy those, but write the code from the standard and
   from what Chromium does.
2. **Never guess silently.** When the engine meets a feature it does not support, it records it in
   the feature ledger (`nt.base.Ledger`), so that a screenshot can say what it could not honor.
3. **Lengths are `nt.base.Lu`** in layout and paint. No `f64` for positions.
4. **Ids, not references.** Nodes, boxes and styles are 32-bit ids into columns that one owner holds.
5. **Never hold the page while calling V8.** Take the page, do the work, put it back, then call
   JavaScript.
6. **Dependencies only point down** the list in the architecture document. Engine packages reach the
   system only through services, so every engine test runs on Linux without V8 or Skia.
7. **Page content is hostile.** Use `std.SecureMap` for keys that come from a page. Bound recursion
   and sizes. Use `@overflow(wrap)` or `Lu` for arithmetic on page data, since an overflow trap ends
   the context. `std.Unsafe` belongs in `native/` only.
8. **Hot loops do not allocate.** Prove it with `@budget(max_heap_allocs: 0)` on a test wrapper. Add
   assembly only with a benchmark that shows the gain.
9. **Don't tie the design to Macs.** Other chips and systems come later. Whatever
   depends on one, such as assembly, Metal, VideoToolbox, the sandbox, the Keychain, system fonts or a
   system folder, sits behind a small interface in one place in `native/`. A portable version stands
   beside it, and a test shows that both give the same result. Choose when building, so that the M1
   pays nothing. Don't assume the page size, the size of a cache line or unused address bits.
   [The design](docs/architecture.md#what-if-the-next-machine-isnt-a-mac) has the list. This asks for
   no port now: tune for the M1.

10. **A cache is the last resort.** It often hides a slow design. First remove the work, then lay the data out
    better, then use SIMD or assembly. A cache stays only with a measurement of what it saves, a size limit,
    and a rule for when an entry is stale. `docs/performance.md` lists each one with all three.

## Before you open a pull request

`blood check && blood lint`, the tests near your change, and run the harness fixtures for your area. While you
work, re-run only the tests that failed. Keep pull requests small and self-contained.

**CI holds every match with Chromium.** The Linux job runs all fixtures and fails, with a line that
starts with `regressions:`, when a check in `harness/expected/linux-x64.json` stops matching. To see why:

```sh
tools/build.sh   # the program we ship, in out/nosferatab
node harness/runner/bin/harness.mjs refs   # once, and after fixtures change
node harness/runner/bin/harness.mjs run --browser "$PWD/out/nosferatab" --tolerance-channel 2 \
  --expectations harness/expected/linux-x64.json
```

`harness/out/index.html` then shows both pictures and the wrong elements. When your change makes more
match, add `--update-expectations` and commit the file. Taking a check off the list needs a reason in
the pull request.

Blood is pre-alpha: `blood guide` is the authority on syntax, and
[docs/blood-notes.md](docs/blood-notes.md) lists what we learned the hard way. Add to it.

## CI and merging

**Read [docs/merging.md](docs/merging.md) before you merge anything.** It has the rules for merge trains, the queue,
`tools/merge.sh`, and what must be green on Linux and macOS. The three that matter most: merge only with
`tools/merge.sh`, never push to a branch that is not your own, and when a macOS run on `main` fails, nothing else merges
until it is fixed.
