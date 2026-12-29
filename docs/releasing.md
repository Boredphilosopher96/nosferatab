# Releasing

For whoever publishes a version. A release is a GitHub release `vVERSION` and one formula in
[the tap](https://github.com/Boredphilosopher96/homebrew-tap), which other projects share.

1. Raise `VERSION` in `app/run.blood`, add `## VERSION` to `CHANGELOG.md`, and merge both. The changelog's text becomes the
   release notes.
2. Publish the release, in one of two ways:
   - **GitHub's Mac:** start the workflow "release build" on `main` with "publish" on. It builds for macOS and Linux, tries
     both programs and Homebrew, and then publishes, in about 20 minutes. GitHub cancels it after 15 minutes when no Mac is free. Don't
     queue it again and again; take the other way.
   - **Your Mac:** `BREW_TRIAL=~/brew-trial tools/homebrew/try-release.sh COMMIT` does the same work and prints where the
     archive is. On Linux `tools/release.sh` builds the other one, and `tools/linux-test.sh` tries it on clean systems.
     `tools/homebrew/publish.sh --linux LINUX-ARCHIVE LINUX-ARM-ARCHIVE ARCHIVE COMMIT` checks both, and with `--write` publishes them.
3. `tools/homebrew/add-to-tap.sh VERSION` shows what it would write. With `--write` it adds or updates `nosferatab.rb`, as
   one commit, and touches nothing else in the tap.
4. Try it: start the workflow "try the published release" for Linux. On a Mac run `brew upgrade nosferatab`, then
   `nosferatab doctor`.

**To publish right after a merge,** build both archives from the last commit of the pull request. `publish.sh` takes them for
the merge commit if nothing that goes into the program differs.

**A crash stops a release.** The crash line says where in the program it happened. The workflow prints the function and keeps
the unstripped program. When something ends without a reason, run it with `MallocScribble=1` on macOS or
`MALLOC_PERTURB_=85` on Linux, which overwrite freed memory.
