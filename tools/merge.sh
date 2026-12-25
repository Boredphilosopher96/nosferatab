#!/usr/bin/env bash
# The only way to merge a pull request. Run it on the pull request's branch with everything committed:
#
#   tools/merge.sh [--squash] [--mac-tested COMMIT]
#
# It pushes the branch, then merges the newest main into it in a separate checkout and tests that
# combination there. It waits until Linux is green for the branch's newest commit. Then it merges, and
# waits until Linux is green on main. If main moved meanwhile, it first checks the new combination,
# and tests again when main changed a package that this branch changes or builds on.
#
# macOS must pass too when the branch changes native/, .github/, workspace.blood or the Blood
# installer. Instead of waiting for a GitHub runner, --mac-tested names the commit that passed on Sam's
# Mac. It may be an older commit of the branch as long as the branch's own change to those files is still
# the same, so merging main into the branch doesn't lose the pass. The merge message records it. A macOS
# job that failed always stops the merge, also on an earlier commit when macOS has not passed since.
#
# The branch gets no new commits, so running this again keeps its CI results and its place in the
# queue for a macOS runner. Your checkout stays as it is, and several threads can run this at once.
set -euo pipefail
{ # Bash reads all of a block before running it, so changing this file meanwhile is harmless.
cd "$(git rev-parse --show-toplevel)"
export PATH="$HOME/.local/blood:$PATH"

stop() { echo "merge: $*" >&2; exit 1; }
say() { echo "merge: $*" >&2; }

method=merge mac=
while [ $# -gt 0 ]; do
  case "$1" in
    --squash) method=squash; shift ;;
    --mac-tested) mac=${2:?name the commit that passed on the Mac}; shift 2 ;;
    *) stop "unknown option $1" ;;
  esac
done

branch=$(git symbolic-ref --short HEAD) || stop "check out the pull request's branch first"
[ "$branch" != main ] || stop "check out the pull request's branch first"
[ -z "$(git status --porcelain --untracked-files=no)" ] || stop "commit your changes first"
head=$(git rev-parse HEAD)
if [ -n "$mac" ]; then
  [[ "$mac" =~ ^[0-9a-f]{40}$ ]] || stop "--mac-tested needs the full commit id, all 40 characters"
fi
repo=$(git remote get-url origin | sed -E 's#(\.git)?/?$##; s#.*[:/]([^/]+/[^/]+)$#\1#')
api="repos/$repo"
number=$(gh api "$api/pulls?state=open&head=${repo%%/*}:$branch" -q '.[0].number // empty')
[ -n "$number" ] || stop "no open pull request for $branch"

# Another checkout of the same clone may be fetching too, so try again.
fetch_main() { git fetch -q origin main || { sleep 2; git fetch -q origin main; }; }
mac_paths=(native .github workspace.blood tools/install-blood.sh)
# own_change COMMIT: what the branch itself changes in those files up to a commit, without line numbers,
# which move when main changes the same file.
own_change() {
  git diff --no-ext-diff --no-color --binary "origin/main...$1" -- "${mac_paths[@]}" | sed '/^index /d; s/^@@ .*/@@/'
}
fetch_main
if [ -n "$mac" ] && [ "$mac" != "$head" ]; then
  git merge-base --is-ancestor "$mac" "$head" 2> /dev/null || stop "the Mac tested $mac, which is not a commit of $branch"
  ! git merge-base --is-ancestor "$mac" origin/main || stop "the Mac tested $mac, which is main, not $branch"
  cmp -s <(own_change "$mac") <(own_change "$head") \
    || stop "the Mac tested $mac, but since then $branch changed what it does in: ${mac_paths[*]}"
fi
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
  todo=$(packages "origin/main...$head")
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
# Puts the branch and the newest main together in the separate checkout, and checks the result.
combine() {
  git checkout -q --detach "$head"
  git merge -q --no-edit origin/main || stop "conflicts with main: merge main into $branch, resolve them, and run this again"
  blood pkg fetch
  blood check || stop "blood check fails with the newest main merged in"
  blood lint > /dev/null 2>&1 || stop "blood lint finds something: run it and see the lines without \"advice\""
}
# Tests everything. Blood remembers which tests passed on the same code, so only what is new to this
# machine runs. A machine that can't build the native libraries tests the changed engine packages.
tests() {
  local all
  if native/deps/build.sh; then
    blood test || stop "tests fail with the newest main merged in"
  else
    all=$(packages "origin/main...$head" | grep -vE '^(native|app)' || true)
    say "the native libraries don't build here, so testing only: ${all:-nothing}"
    # shellcheck disable=SC2086
    if [ -n "$all" ]; then blood test $all || stop "tests fail with the newest main merged in"; fi
  fi
}
# checks COMMIT: the newest run of each check, as NAME STATUS CONCLUSION.
checks() {
  gh api "$api/commits/$1/check-runs?per_page=100" \
    -q '.check_runs | group_by(.name)[] | max_by(.id) | [.name, .status, .conclusion // "-"] | @tsv' || true
}
# linux COMMIT: waits for every check that isn't on macOS. Fails unless Linux passed and none failed.
linux() {
  local end=$((SECONDS + 3600)) runs
  while [ $SECONDS -lt $end ]; do
    runs=$(checks "$1" | grep -vi macos || true)
    if grep -q $'^linux-x64\tcompleted' <<< "$runs" && ! grep -qv $'\tcompleted\t' <<< "$runs"; then
      if grep -vE $'\t(success|skipped|neutral)$' <<< "$runs" >&2; then return 1; fi
      grep -q $'^linux-x64\tcompleted\tsuccess$' <<< "$runs"
      return
    fi
    sleep 10
  done
  say "Linux took longer than an hour"
  return 1
}
# The state of macOS for this branch: failed, passed (on its newest commit) or open.
macos() {
  local commit runs
  for commit in $(git rev-list --first-parent -n 20 "$head" ^origin/main); do
    runs=$(checks "$commit" | grep -i macos || true)
    if grep -qE $'\t(failure|timed_out|startup_failure|action_required)$' <<< "$runs"; then echo failed; return; fi
    if [ "$commit" = "$mac" ]; then break; fi
    if grep -q $'^macos-arm64\tcompleted\tsuccess$' <<< "$runs"; then
      if [ "$commit" = "$head" ]; then echo passed; return; fi
      break
    fi
  done
  if [ -n "$mac" ]; then echo passed; else echo open; fi
}

git push -q origin "$head:refs/heads/$branch"
needs_mac=
if ! git diff --quiet "origin/main...$head" -- "${mac_paths[@]}"; then needs_mac=1; fi

say "testing $branch with the newest main"
here=$PWD
mkdir -p native/deps/cache
trial=$(mktemp -d)
trap 'cd "$here"; git worktree remove --force "$trial/repo" 2> /dev/null || true; rm -rf "$trial"' EXIT
git worktree add -q --detach "$trial/repo" "$head"
for lib in native/*/lib; do if [ -d "$lib" ]; then cp -R "$lib" "$trial/repo/$lib"; fi; done
ln -s "$here/native/deps/cache" "$trial/repo/native/deps/cache"
cd "$trial/repo"
combine
tests

say "waiting for CI on #$number"
linux "$head" || stop "Linux is not green on #$number"
end=$((SECONDS + 3600))
while :; do
  state=$(macos)
  [ "$state" != failed ] || stop "a macOS job failed on #$number, and macOS has not passed since"
  if [ -z "$needs_mac" ] || [ "$state" = passed ]; then break; fi
  [ $SECONDS -lt $end ] || stop "no macOS result after an hour. Ask for a run on the Mac, or run this again: the job keeps its place"
  sleep 20
done

body=()
if [ -n "$mac" ]; then
  if [ $method = squash ]; then text=$(git log --reverse --no-merges --format='* %B' "origin/main..$head"); else text=$(gh api "$api/pulls/$number" -q .title); fi
  note="macOS: passed on Sam's Mac at $mac."
  if [ "$mac" != "$head" ]; then
    note+=" The merged commit is $head, which was not tested there. The branch's own change to ${mac_paths[*]} is identical in both."
  fi
  body=(-f "commit_message=$text"$'\n\n'"$note")
fi
merged=
for round in 1 2 3 4 5 6 7 8; do
  tested=$(git rev-parse origin/main)
  fetch_main
  if [ "$tested" != "$(git rev-parse origin/main)" ]; then
    say "main moved, so checking the new combination"
    news=$(packages "$tested..origin/main")
    combine
    if grep -qxF -f <(reach) <<< "$news"; then tests; fi
    continue
  fi
  [ "$(macos)" != failed ] || stop "a macOS job failed on #$number, and macOS has not passed since"
  # GitHub needs a moment to notice a push, and refuses until then.
  if merged=$(gh api -X PUT "$api/pulls/$number/merge" -f merge_method=$method -f sha="$head" ${body[@]+"${body[@]}"} -q .sha); then break; fi
  merged=
  sleep 3
done
[ -n "$merged" ] || stop "GitHub refused the merge, or main moved too often. Run this again"
say "#$number is merged as ${merged:0:8}. Waiting for Linux on main"
linux "$merged" || stop "main is red after your merge. You post the only fix, now. Others wait for it"
say "main is green"
exit 0
}
