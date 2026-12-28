# CI and merging

For whoever merges, people and agents. The rules for the code itself are in [AGENTS.md](../AGENTS.md).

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
- **GitHub protects `main`**, for everyone, the maintainer too: it changes only through a pull request whose
  `linux-x64` is green, and can't be force-pushed or deleted. No approval is needed, because there is one maintainer.
  GitHub takes a merge commit or a squash. The rule is a safety net and knows less than `tools/merge.sh`: any label that
  is set starts a run whose `linux-x64` is skipped, and GitHub counts that as green.
- **Wait only for tests that your files can affect.** A change to the engine, the driver or the program waits for Linux.
  Docs, skills, the website and CI itself wait for no browser test. CI skips those tests by itself only for docs so far.
- **Changes to docs only** (`docs/`, `*.md` outside `third_party/`, issue templates) don't wait for tests. CI sees that and
  `linux-x64` is green within a minute. `tools/merge.sh` then merges without the queue. The commands in the docs are tried
  on `main` afterwards. If the queue is testing a round at that moment, it starts again.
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
  `workspace.blood` or `tools/install-blood.sh` macOS too: either GitHub's runner, or a full pass on the maintainer's Mac on
  the very commit that is merged.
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
- Linux runs for everything but docs, as two parallel jobs: `linux code` checks, lints and tests, and `linux program` builds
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
