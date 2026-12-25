#!/usr/bin/env bash
# The only way to merge a pull request. Run it on the pull request's branch with everything committed:
#
#   tools/merge.sh          [--squash]
#
# It merges the newest main into the branch, checks and tests the result, pushes it and waits for CI.
# Then it takes its turn, looks once more at what others merged meanwhile, merges the pull request, and
# waits until main is green. Run it again after fixing whatever it stops at. It takes 5 to 10 minutes, and
# longer when a macOS runner is needed, so run it in the background.
#
# Turns are kept in the branch `merge-lock`. Its newest commit says who holds the turn or that nobody
# does. Taking a turn is a plain push on top of the commit we read, which git refuses to all but one.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
export PATH="$HOME/.local/blood:$PATH"

method=merge
[ "${1:-}" = --squash ] && method=squash
turn_limit=300 # A turn older than this many seconds was abandoned.

stop() { echo "merge: $*" >&2; exit 1; }
say() { echo "merge: $*" >&2; }

branch=$(git symbolic-ref --short HEAD) || stop "check out the pull request's branch first"
[ "$branch" != main ] || stop "check out the pull request's branch first"
[ -z "$(git status --porcelain --untracked-files=no)" ] || stop "commit your changes first"
repo=$(git remote get-url origin | sed -E 's#(\.git)?/?$##; s#.*[:/]([^/]+/[^/]+)$#\1#')
api="repos/$repo"
number=$(gh api "$api/pulls?state=open&head=${repo%%/*}:$branch" -q '.[0].number // empty')
[ -n "$number" ] || stop "no open pull request for $branch"

# The packages that this pull request changes.
packages() {
  git diff --name-only origin/main...HEAD | while read -r f; do
    d=$(dirname "$f")
    while [ "$d" != . ] && [ ! -f "$d/package.blood" ]; do d=$(dirname "$d"); done
    if [ "$d" != . ]; then echo "$d"; fi
  done | sort -u
}
verify() {
  local all
  if git diff --name-only origin/main...HEAD | grep -qE '^(native|app)/'; then native/deps/build.sh; fi
  blood pkg fetch
  blood check || stop "blood check fails with the newest main merged in"
  blood lint > /dev/null 2>&1 || stop "blood lint finds something: run it and see the lines without \"advice\""
  all=$(packages)
  if [ -n "$all" ]; then
    # shellcheck disable=SC2086
    blood test $all || stop "tests fail with the newest main merged in"
  fi
}
merge_main() {
  git fetch -q origin main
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

turn_of() { git log -1 --format=%s "$1"; }
pass_turn() { # message, on top of $tip. Sets tip.
  local next
  next=$(git commit-tree "$(git hash-object -t tree -w /dev/null)" ${tip:+-p "$tip"} -m "$1")
  git push -q origin "$next:refs/heads/merge-lock" 2>/dev/null || return 1
  tip=$next
}
holding=
take_turn() {
  local end=$((SECONDS + 1200)) age
  while :; do
    tip=
    if git fetch -q origin merge-lock 2>/dev/null; then tip=$(git rev-parse FETCH_HEAD); fi
    age=$turn_limit
    if [ -n "$tip" ] && [[ $(turn_of "$tip") == held* ]]; then age=$(($(date +%s) - $(git log -1 --format=%ct "$tip"))); fi
    if [ "$age" -ge $turn_limit ] && pass_turn "held by #$number"; then holding=1; return; fi
    [ $SECONDS -lt $end ] || stop "no turn within 20 minutes"
    sleep 5
  done
}
end_turn() {
  if [ -n "$holding" ]; then
    holding=
    pass_turn "free after #$number" || say "the turn was taken over, so it ran longer than $turn_limit s"
  fi
}
trap end_turn EXIT

say "merging main into $branch and testing"
merge_main
verify
git push -q origin "HEAD:refs/heads/$branch"
say "waiting for CI on #$number"
sleep 5
checks "$(git rev-parse HEAD)" || stop "CI is red on #$number"

say "waiting for a turn"
take_turn
base=$(git rev-parse origin/main)
git fetch -q origin main
if [ "$base" != "$(git rev-parse origin/main)" ]; then
  say "main moved, so testing with it once more"
  merge_main
  verify
  git push -q origin "HEAD:refs/heads/$branch"
fi
git fetch -q origin merge-lock
[ "$(git rev-parse FETCH_HEAD)" = "$tip" ] || { holding=; stop "testing took so long that another thread took the turn. Run this again"; }
# GitHub needs a moment to notice the push.
for try in 1 2 3 4 5 6; do
  if merged=$(gh api -X PUT "$api/pulls/$number/merge" -f merge_method=$method -f sha="$(git rev-parse HEAD)" -q .sha); then break; fi
  merged=
  sleep 3
done
[ -n "$merged" ] || stop "GitHub refused the merge"
end_turn
say "#$number is merged as ${merged:0:8}. Waiting for Linux on main"
sleep 5
checks "$merged" linux || stop "main is red after your merge. You post the only fix, now. Others wait for it"
say "main is green"
