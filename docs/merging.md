# CI and merging

For whoever merges, people and agents. Code rules are in [AGENTS.md](../AGENTS.md).

## Which path does my change take?

| Your change touches | What it waits for | How it merges |
|---|---|---|
| Only docs, skills, the website, CI itself, or tools no test starts | Nothing: `linux-x64` is green within a minute | `tools/merge.sh`, without the queue. A round the queue is testing restarts |
| The engine, the driver or the program | The Linux tests its files can affect | `tools/merge.sh`, through the queue |
| `native/`, `.github/actions/native/`, `workspace.blood` or `tools/install-blood.sh` | Linux, and macOS: GitHub's runner, or a full pass on the maintainer's Mac on the very commit merged | `tools/merge.sh`, with `--mac-tested COMMIT` for a Mac pass |
| `.github/` or `tools/merge.sh` | Linux | The design thread reads and merges it, since these decide what the queue does |
| Work others are also changing | A train ([below](#trains)) | The design thread |

A macOS job that failed blocks the merge in every case, until macOS passes on a newer commit.

## Rules

- **Merge only with `tools/merge.sh`,** on your branch with everything committed. It waits for your checks, queues the pull
  request and waits for the outcome, usually minutes, so run it in the background. Merge `main` into your branch only if
  they conflict. If it says your pull request was dropped, fix the reason and run it again.
- **Never push to a branch that isn't yours.** `main` changes only through pull requests.
- **GitHub protects `main`** for everyone, the maintainer too: only through a pull request with `linux-x64` green, by merge
  commit or squash, never force-pushed or deleted. No approval needed, since there is one maintainer.
- **When `main` is broken,** the queue drops everyone and says so. The thread whose merge broke it posts the only fix, at
  once; everyone else waits and sends no fix of their own.
- **A macOS failure on `main` stops all other merges** until whoever merged the cause fixes or reverts it.

## The queue

`.github/workflows/queue.yml` takes up to 8 pull requests in the order they joined, tests them together with `main`, and
merges them one by one. If a test fails, it finds the first pull request that breaks it, merges those before it, drops
that one and continues. Don't merge around it, and don't set its `queue` label by hand.

A test result counts for every combination that differs only in files no test covers, by `same_to_tests` in
`.github/queue/rules.sh`. So a docs merge doesn't restart a round, and a pull request that passed isn't tested again
unless `main` has gained something else since.

- **`--first`** holds the queue for one pull request, so nothing lands before it, even while its tests run. For a large
  one others keep getting ahead of, when the coordinator says so. Other `tools/merge.sh` runs wait and say for whom.
- **`--direct`** merges without the queue. Only for a broken queue or a broken `main`, when the coordinator says so: a
  direct merge of anything tests cover restarts the queue's round.

## Trains

Since 2026-12-26, finished pull requests that others' work touches are joined on one branch, `train-N`, by the design
thread, which resolves conflicts once, runs everything once on Linux and once on a Mac, and merges them together.

- Run `blood check` and **only the tests near your change**; the full run happens once per train.
- Push, and send the design thread the full commit and what others should know when joining it. Don't merge `main` into
  your branch, ask for a Mac pass or run `tools/merge.sh`.
- If it conflicts with the train, you get the train's branch: merge it into yours, resolve what you know best, send the
  new commit.
- A failure in the train's run goes back to the thread that caused it. If the fix takes more than a few minutes, the train
  leaves without that change.
- A small fix touching nothing others work on can still go alone, as above.
- **A train that changes how much work or memory a page costs** also gets Mac timings before merging: the CI suite and the
  development loop (`harness/perf/loop`), React and the dashboard. Mind machine and model usage.

## What runs where

A job runs only when its result can change. `tests_for` in `.github/queue/rules.sh` decides which half of the Linux tests
a change needs; an unknown file needs both.

| | Pull request | Queue | `main` |
|---|---|---|---|
| `linux code`: check, lint, all tests | when a package can change | the same, but not again for files that passed | only when these files have not passed |
| `linux program`: Playwright, sign-ins, examples, every fixture | when the program or `harness/`, `examples/`, `tools/` can change | the same | the same |
| A part of the web platform tests | with `linux program` | no | with `linux program` |
| Crashes, an agent's session, instruction counts | no | no | yes |
| macOS | label `macos`, or a change to how the libraries are built there | no | by hand |
| `conformance`: the harness itself | changed fixtures, or all when the runner changed | no | no |

`linux-x64` reports for both halves, and merging looks only at it. Once a day `main` runs both halves in full if it
changed, which also renews the cache pull requests start from.

## macOS

- **On `main` only by hand** (`.github/workflows/macos.yml`), before a release for example. GitHub often had no Mac free,
  cancelled jobs, and so marked good commits failed. Nothing else confirms a change on macOS that merged without a train.
- **Add the `macos` label** to a `native/` change merging without a train, and to an engine change using arm64-specific
  assembly or SIMD paths, or whose result depends on floating-point details. For the last two the merge doesn't wait for
  that run, so wait for it yourself before running the tool.
- **A full pass on the Mac** is `native/deps/build.sh`, check, lint, all tests, `tools/build.sh`, signing,
  `tools/large-test.sh`, the crash, lanes, workers, compiled and deployments tests, `tools/check-sandbox.py` with the signed
  program, `harness/idp/check.py` without `--ask`, and the Playwright project. `NOSFERATAB_HOME` is a temporary folder and
  `NODE_USE_SYSTEM_CA` is unset, so nothing touches the real Keychain.
- **The `measure` label** runs our figures on GitHub's macOS (`.github/workflows/measure.yml`): fixtures, speed, memory and
  two Playwright sessions, with Chromium and Lightpanda in the same job. It holds a scarce machine for about an hour, so
  only a merge train gets it, once.
