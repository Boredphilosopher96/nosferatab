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
  `linux-x64` is green, by a merge commit or a squash, and can't be force-pushed or deleted. No approval is needed, because
  there is one maintainer.
- **Wait only for tests that your files can affect.** Docs, skills, the website, CI itself and tools that no test starts wait for
  none: `linux-x64` is green within a minute, and `tools/merge.sh` merges without the queue. If the queue is testing a
  round at that moment, it starts again. A change to the engine, the driver or the program waits for Linux.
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
- **What must be green to merge:** Linux on GitHub, always. For a change to `native/`, `.github/actions/native/`,
  `workspace.blood` or `tools/install-blood.sh` macOS too: either GitHub's runner, or a full
  pass on the maintainer's Mac on the very commit that is merged. Trains take the Mac.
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
- **What runs where.** A job runs only when its result can change. `tests_for` in `.github/queue/rules.sh` decides which
  half of the Linux tests a change needs, and a file it doesn't know needs both.

  | | Pull request | Queue | `main` |
  |---|---|---|---|
  | `linux code`: check, lint, all tests | when a package can change | the same, but not again for files that passed | only when these files have not passed |
  | `linux program`: Playwright, sign-ins, examples, every fixture | when the program or `harness/`, `examples/`, `tools/` can change | the same | the same |
  | A part of the web platform tests | with `linux program` | no | with `linux program` |
  | Crashes, an agent's session, instruction counts | no | no | yes |
  | macOS | label `macos`, or a change to how the libraries are built there | no | by hand |
  | `conformance`: the harness itself | changed fixtures, or all when the runner changed | no | no |

  `linux-x64` reports for both halves, and merging looks only at that. Once a day, `main` runs both halves in full if it
  changed, which also renews the cache that pull requests start from.
- **macOS runs on `main` only by hand** (`.github/workflows/macos.yml`), before a release for example. GitHub often had no
  Mac free, cancelled the jobs, and so marked good commits as failed. Nothing else confirms a change on macOS that merged
  without a train.
- **Add the `macos` label** to a change to `native/` that merges without a train, and to an engine change that uses arm64
  assembly or SIMD paths specific to arm64, or whose result depends on floating-point details. For the last two the merge
  doesn't wait for that run, so wait for it yourself before you start the tool.
- **The label `measure`** runs our figures on GitHub's macOS (`.github/workflows/measure.yml`): fixtures,
  speed, memory and two Playwright sessions, with Chromium and Lightpanda in the same job. It takes a
  scarce machine for about an hour, so only a merge train gets it, once.
- **A macOS failure on `main` stops all other merges** until it is fixed. Whoever merged the change
  that broke it fixes or reverts it at once.
