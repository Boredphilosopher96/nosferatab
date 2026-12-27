# Rules for contributors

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
9. **Don't tie the design to Macs.** Sam wants other chips and systems later (2026-12-26). Whatever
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

- **Trains, since 2026-12-26.** Finished pull requests are joined on one branch, `train-N`, by the design
  thread, which solves their conflicts once, runs everything once on Linux and once on a Mac, and merges
  them together. So when your change is done:
  - Run `blood check` and **only the tests near your change**. The whole run happens once per train.
  - Push, and send the design thread the full commit, with what others should know when they join it.
    Don't merge `main` into your branch, ask for a Mac pass or start `tools/merge.sh` for it.
  - If it conflicts with the train, you get the train's branch. Merge that into yours, solve what you
    know best, and send the new commit.
  - A failure in the train's run comes back to the thread whose change caused it. If the fix takes
    longer than a few minutes, the train leaves without that change.
  - A small fix that touches nothing others work on can still go alone, as below.
- **Merge only with `tools/merge.sh`**, run on your branch with everything committed. It waits for your
  checks, puts the pull request in the merge queue and waits for the outcome, usually a few minutes,
  so run it in the background. You don't need to merge `main` into your branch first, unless they
  conflict. When it says that your pull request was dropped, fix the reason and run it again.
- **The merge queue** (`.github/workflows/queue.yml`) takes up to 8 pull requests in the order they
  joined, tests them together with `main`, and merges them one by one. If a test fails, it finds the
  first pull request that breaks it, merges those before it, drops that one, and goes on with the rest.
  So `main` always holds exactly what was tested. Don't merge around it, and don't set its label
  `queue` by hand.
- **`tools/merge.sh --first`** holds the queue for one pull request, so that nothing else lands before it,
  also while its tests still run. It is for a large one that others keep getting in the way of, when the
  coordinator says so. Your own `tools/merge.sh` then waits and says for whom.
- **Changes to `.github/` or `tools/merge.sh`** don't go through the queue, because they decide what it
  does. The design thread reads them and merges them.
- **`tools/merge.sh --direct`** merges without the queue. It is only for a broken queue or a broken
  `main`, when the coordinator says so: every direct merge makes the queue start its round again.
- **What must be green to merge:** Linux on GitHub, always. For a change to `native/`, `.github/`,
  `workspace.blood` or `tools/install-blood.sh` macOS too: either GitHub's runner, or a full pass on Sam's Mac on
  the very commit that is merged (Sam allowed this on 2026-12-25, and the use of the Mac again on 2026-12-26).
  Trains take the Mac. The queue's own files (`.github/queue/`, `queue.yml`) run only on Linux and need no macOS.
  A macOS job that failed stops the merge in every case, until macOS passes on a newer commit.
- **A full pass on the Mac** is `native/deps/build.sh`, check, lint, all tests, `tools/build.sh`, signing,
  `tools/large-test.sh`, the crash, lanes, workers, compiled and deployments tests, `tools/check-sandbox.py` with the
  signed program, `harness/idp/check.py` without `--ask`, and the Playwright project. `NOSFERATAB_HOME` is a
  temporary folder there and `NODE_USE_SYSTEM_CA` is not set, so that nothing touches the real Keychain.
- **A train that changes how much work or memory a page costs** also gets timings on the Mac before it merges:
  the CI suite and the development loop (`harness/perf/loop`), React and the dashboard. Mind the usage of
  machines and models.
- **Never push to a branch that is not your own.** `main` changes only through pull requests.
- **When `main` is broken,** the queue drops everyone and says so. The thread whose merge broke it posts
  the only fix, at once. Everyone else waits, and does not send a fix of their own.
- Linux always runs, as two parallel jobs: `linux code` checks, lints and tests, and `linux program` builds
  the program and tries it. `linux-x64` is green when both are, and it is the one that merging looks at.
  macOS arm64 runs for changes to `.github/`, for any pull request labeled `macos`,
  and on `main`. Merge trains (branches named `train-N`) run all macOS checks on a Mac of our own instead,
  unless they have the label. GitHub's runners are scarce, so a change to
  `native/` that wants to merge without a train needs that label first, and
  everything else is confirmed on macOS after the merge. A newer push cancels the older run of the
  same pull request, and so does merging or closing it. The macOS tests run as three parallel jobs, whose
  folders `.github/actions/test/part.sh` lists, beside a fourth that builds and tries the program.
- On `main`, Linux runs after every batch. macOS runs one job at a time, always finishes it, and tests
  the newest `main` at the moment it starts, which its summary names. So one macOS run can cover
  several merges.
- **Add the `macos` label** to an engine change that uses arm64 assembly or SIMD paths specific to
  arm64, or whose result depends on floating-point details. The merge doesn't wait for that run, so
  wait for it yourself before you start the tool.
- **The label `measure`** runs our figures on GitHub's macOS (`.github/workflows/measure.yml`): fixtures,
  speed, memory and two Playwright sessions, with Chromium and Lightpanda in the same job. It takes a
  scarce machine for about an hour, so only a merge train gets it, once.
- **A macOS failure on `main` stops all other merges** until it is fixed. Whoever merged the change
  that broke it fixes or reverts it at once.
