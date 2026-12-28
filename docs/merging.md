# CI and merging

For whoever merges, people and agents. Code rules are in [AGENTS.md](../AGENTS.md).

## Which path does my change take?

| Your change touches | What it waits for | How it merges |
|---|---|---|
| Only docs, skills, the website, CI itself, or tools no test starts | Nothing: `linux-x64` is green within a minute | `tools/merge.sh`, without the queue |
| The engine, the driver or the program | The Linux tests its files can affect | `tools/merge.sh`, through the queue |
| `native/`, `.github/actions/native/`, `workspace.blood` or `tools/install-blood.sh` | Linux, and macOS: GitHub's runner, or a full pass on the maintainer's Mac on the very commit merged | `tools/merge.sh`, with `--mac-tested COMMIT` for a Mac pass |
| `.github/` or `tools/merge.sh` | Linux | The design thread reads and merges it, since these decide what the queue does |
| Work others are also changing | A train ([below](#trains)) | The design thread |

A macOS job that failed blocks the merge in every case, until macOS passes on a newer commit.

## Rules

- **Merge only with `tools/merge.sh`,** on your branch with everything committed. It waits for checks and the queue, usually
  minutes. Merge `main` into your branch only on a conflict. If your pull request was dropped, fix the reason and rerun.
- **Never push to a branch that isn't yours.** `main` changes only through pull requests.
- **GitHub protects `main`** for everyone, the maintainer too: only through a pull request with `linux-x64` green, by merge
  commit or squash, never force-pushed or deleted.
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

The design thread joins finished pull requests that others' work touches on one branch, `train-N`, runs everything once on
Linux and once on a Mac, and merges them together.

- Run `blood check` and only the tests near your change. Push and send the design thread the full commit. Don't merge
  `main` into your branch, ask for a Mac pass or run `tools/merge.sh`.
- On a conflict you get the train's branch: merge it into yours, resolve, send the new commit.
- A failure goes back to the thread that caused it; a fix that takes more than a few minutes leaves the train without it.
- A train that changes a page's work or memory also gets Mac timings first (`harness/perf/loop`, React, the dashboard).

## What runs where

A job runs only when its result can change. `tests_for` in `.github/queue/rules.sh` decides which half of the Linux tests
a change needs; an unknown file needs both.

| | Pull request | Queue | `main` |
|---|---|---|---|
| `linux code`: check, lint, all tests | when a package can change | the same, but not again for files that passed | only when these files have not passed |
| `linux program`: Playwright, sign-ins, examples, every fixture | when the program or `harness/`, `examples/`, `tools/` can change | the same | the same |
| A part of the web platform tests | with `linux program` | no | with `linux program` |
| Crashes, an agent's session, instruction counts | trains (`train-N`) | with `linux program` | unless the queue did it |
| macOS | label `macos`, or a change to how the libraries are built there | no | by hand |
| `conformance`: the harness itself | changed fixtures, or all when the runner changed | no | no |

`linux-x64` reports for both halves, and merging looks only at it. Once a day `main` runs both halves in full if it
changed, which also renews the cache pull requests start from.

## macOS

- **On `main` only by hand** (`.github/workflows/macos.yml`), since GitHub often has no Mac free.
- **Add the `macos` label** to a `native/` change merging without a train, and to an engine change with arm64 assembly,
  SIMD paths or results that depend on floating-point details. For the last two the merge doesn't wait: wait yourself.
- **A full pass on the Mac**: `native/deps/build.sh`, check, lint, all tests, `tools/build.sh`, signing,
  `tools/large-test.sh`, the crash, lanes, workers, compiled and deployments tests, `tools/check-sandbox.py` with the signed
  program, `harness/idp/check.py` without `--ask`, and the Playwright project. Set `NOSFERATAB_HOME` to a temporary folder
  and unset `NODE_USE_SYSTEM_CA`, so nothing touches the real Keychain.
- **The `measure` label** runs our figures against Chromium and Lightpanda on GitHub's macOS
  (`.github/workflows/measure.yml`). It holds a scarce machine for about an hour: once per train only.
