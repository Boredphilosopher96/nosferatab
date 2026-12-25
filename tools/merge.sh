#!/usr/bin/env bash
# The only way to merge a pull request. Run it on the pull request's branch with everything committed:
#
#   tools/merge.sh [--squash]
#
# It merges the newest main into the branch, checks and tests the result, pushes it and waits for CI.
# If main moved meanwhile, it checks the new combination here, which takes seconds, and tests it again
# only when main changed a package that this branch changes or builds on. Then it merges at once and
# waits until Linux is green on main. Several threads can run it at the same time. It pushes only to the
# branch it is run on.
#
# Run it again after fixing whatever it stops at. It takes about 4 minutes, and longer when the pull
# request needs a macOS runner, so run it in the background.
set -euo pipefail
{ # Bash reads all of a block before running it, so merging a newer version of this file is harmless.
cd "$(git rev-parse --show-toplevel)"
export PATH="$HOME/.local/blood:$PATH"

method=merge
[ "${1:-}" = --squash ] && method=squash

stop() { echo "merge: $*" >&2; exit 1; }
say() { echo "merge: $*" >&2; }

branch=$(git symbolic-ref --short HEAD) || stop "check out the pull request's branch first"
[ "$branch" != main ] || stop "check out the pull request's branch first"
[ -z "$(git status --porcelain --untracked-files=no)" ] || stop "commit your changes first"
repo=$(git remote get-url origin | sed -E 's#(\.git)?/?$##; s#.*[:/]([^/]+/[^/]+)$#\1#')
api="repos/$repo"
number=$(gh api "$api/pulls?state=open&head=${repo%%/*}:$branch" -q '.[0].number // empty')
[ -n "$number" ] || stop "no open pull request for $branch"

# The packages that hold the files changed between two commits.
packages() {
  local f d
  git diff --name-only "$1" | while read -r f; do
    d=$(dirname "$f")
    while [ "$d" != . ] && [ ! -f "$d/package.blood" ]; do d=$(dirname "$d"); done
    if [ "$d" != . ]; then echo "$d"; fi
  done | sort -u
}
# The packages that this pull request changes, and everything they build on.
reach() {
  local todo done='' d name dep
  todo=$(packages origin/main...HEAD)
  while [ -n "$todo" ]; do
    d=$(head -1 <<< "$todo") todo=$(tail -n +2 <<< "$todo")
    if grep -qxF "$d" <<< "$done"; then continue; fi
    done+="$d"$'\n'
    for name in $(grep -oE 'Dep \{ name: "[^"]+"' "$d/package.blood" | cut -d'"' -f2); do
      dep=$(grep -lE "^ *name: \"$name\"" -- */*/package.blood app/package.blood | head -1 || true)
      if [ -n "$dep" ]; then todo+=$'\n'$(dirname "$dep"); fi
    done
    todo=$(sed '/^$/d' <<< "$todo")
  done
  printf %s "$done"
}
check() {
  blood pkg fetch
  blood check || stop "blood check fails with the newest main merged in"
  blood lint > /dev/null 2>&1 || stop "blood lint finds something: run it and see the lines without \"advice\""
}
tests() {
  local all
  if git diff --name-only origin/main...HEAD | grep -qE '^(native|app)/'; then native/deps/build.sh; fi
  all=$(packages origin/main...HEAD)
  if [ -n "$all" ]; then
    # shellcheck disable=SC2086
    blood test $all || stop "tests fail with the newest main merged in"
  fi
}
# Another checkout of the same clone may be fetching too, so try again.
fetch_main() { git fetch -q origin main || { sleep 2; git fetch -q origin main; }; }
merge_main() {
  fetch_main
  git merge -q --no-edit origin/main || stop "conflicts with main: resolve them, commit, and run this again"
}
# checks COMMIT [NAME]: waits until every check of a commit, or only NAME, is done. Fails when one failed.
# When a job ran twice for the commit, the newer run counts.
checks() {
  local end=$((SECONDS + 3600)) runs
  while :; do
    runs=$(gh api "$api/commits/$1/check-runs?per_page=100" \
      -q '[.check_runs[] | select(.name | startswith("'"${2:-}"'"))] | group_by(.name)[] | max_by(.id) | [.name, .status, .conclusion // "-"] | @tsv' || true)
    if [ -n "$runs" ] && ! grep -qvE $'\tcompleted\t' <<< "$runs"; then
      if grep -vE $'\t(success|skipped|neutral)$' <<< "$runs" >&2; then return 1; fi
      return 0
    fi
    [ $SECONDS -lt $end ] || { say "CI took longer than an hour"; return 1; }
    sleep 10
  done
}

say "merging main into $branch and testing"
merge_main
check
tests
git push -q origin "HEAD:refs/heads/$branch"
say "waiting for CI on #$number"
sleep 5
checks "$(git rev-parse HEAD)" || stop "CI is red on #$number"

merged=
for round in 1 2 3 4 5 6 7 8; do
  tested=$(git rev-parse origin/main)
  fetch_main
  if [ "$tested" != "$(git rev-parse origin/main)" ]; then
    say "main moved, so checking the new combination"
    news=$(packages "$tested..origin/main")
    merge_main
    check
    if grep -qxF -f <(reach) <<< "$news"; then tests; fi
    git push -q origin "HEAD:refs/heads/$branch"
    continue
  fi
  # GitHub needs a moment to notice a push, and refuses until then.
  if merged=$(gh api -X PUT "$api/pulls/$number/merge" -f merge_method=$method -f sha="$(git rev-parse HEAD)" -q .sha); then break; fi
  merged=
  sleep 3
done
[ -n "$merged" ] || stop "GitHub refused the merge, or main moved too often. Run this again"
say "#$number is merged as ${merged:0:8}. Waiting for Linux on main"
sleep 5
checks "$merged" linux || stop "main is red after your merge. You post the only fix, now. Others wait for it"
say "main is green"
exit 0
}
