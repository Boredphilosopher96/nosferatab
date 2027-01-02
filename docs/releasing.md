# Releasing

For whoever publishes a version. A release is a GitHub release `vVERSION` and one formula in
[the tap](https://github.com/Boredphilosopher96/homebrew-tap), which other projects share.

1. Raise `VERSION` in `app/run.blood`, add `## VERSION` to `CHANGELOG.md`, and merge both. The changelog's text becomes the
   release notes.
2. Before the merge, on the pull request's branch:
   - Start the workflow "release build". It builds for macOS and Linux and tries both programs and Homebrew, in about 40
     minutes. GitHub cancels its Mac job after 15 minutes when none is free: run the failed jobs again later.
   - Give the pull request the label `versions`. It times the CI suite with this build and the last release in turn, on
     GitHub's Mac. What got worse is fixed or taken out.
   - Run tldraw's own tests twice with this build and the last release in turn, and those of its comments 60 times or more
     with `--repeat-each`. Count the failures of both. 1.0.0 went out with a test that failed in a fifth of its repeats, never
     in 0.1.9, and passed when it ran once.
3. After the merge, start "release build" on `main` with "publish" on and the number of that green run in "from". It
   publishes its archives within a minute or two, and refuses if anything that goes into the program differs since.
   Without "from" it builds again first.
   - **Without GitHub's Mac:** `BREW_TRIAL=~/brew-trial tools/homebrew/try-release.sh COMMIT` does its work on yours and
     prints where the archive is. On Linux `tools/release.sh` builds the other one, and `tools/linux-test.sh` tries it on
     clean systems. `tools/homebrew/publish.sh --linux LINUX-ARCHIVE LINUX-ARM-ARCHIVE ARCHIVE COMMIT` checks all, and
     with `--write` publishes them.
4. `tools/homebrew/add-to-tap.sh VERSION` shows what it would write. With `--write` it adds or updates `nosferatab.rb`, as
   one commit, and touches nothing else in the tap.
5. Start the workflow "try the published release". It installs with Homebrew and with curl on Linux, and on GitHub's Mac
   it also upgrades from the version before.

**The notes of a published release are wrong?** Correct its section in CHANGELOG.md, merge, and start the workflow "correct the
release notes" with the version. The tag and the files stay.

**A crash stops a release.** The crash line says where in the program it happened. The workflow prints the function and keeps
the unstripped program. When something ends without a reason, run it with `MallocScribble=1` on macOS or
`MALLOC_PERTURB_=85` on Linux, which overwrite freed memory.
