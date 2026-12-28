#!/usr/bin/env bash
# The only way to merge a pull request. Run it on the pull request's branch with everything committed:
#
#   tools/merge.sh [--squash] [--mac-tested COMMIT] [--first] [--direct]
#
# It pushes the branch, waits until its checks are green, puts the pull request in the merge queue (the
# label "queue") and waits until it is merged or dropped. The queue is .github/workflows/queue.yml: it
# tests everyone in line together with the newest main and merges what passed, usually in a few minutes.
#
# A pull request that changes nothing the tests cover, such as docs or the website, skips them and the queue.
#
# macOS must pass too when the branch changes native/, its action, workspace.blood or the Blood
# installer. Instead of waiting for a GitHub runner, --mac-tested names the commit that passed on Sam's
# Mac. It may be an older commit of the branch as long as the branch's own change to those files is still
# the same, so merging main into the branch doesn't lose the pass. The merge message records it. A macOS
# job that failed always stops the merge, also on an earlier commit when macOS has not passed since.
#
# --first holds the queue for this pull request (the label "first"): until it is in, nothing else lands,
# also while its tests still run. It is for a large one that others keep getting in the way of, and only
# when the coordinator says so. The hold ends by itself after an hour, or when Linux fails.
#
# --direct merges without the queue, and so spoils the round that the queue is testing. It is for a
# queue that is broken, for a broken main, and for changes to the queue itself, and only when the
# coordinator says so. It tests the branch with the newest main in a separate checkout here, merges, and
# waits until Linux is green on main.
#
# The branch gets no new commits, so running this again keeps its CI results and its place in the queue
# for a macOS runner. Your checkout stays as it is.
set -euo pipefail
{ # Bash reads all of a block before running it, so changing this file meanwhile is harmless.
cd "$(git rev-parse --show-toplevel)"
export PATH="$HOME/.local/blood:$PATH"

stop() { echo "merge: $*" >&2; exit 1; }
say() { echo "merge: $*" >&2; }

method=merge mac='' direct='' first=''
while [ $# -gt 0 ]; do
  case "$1" in
    --squash) method=squash; shift ;;
    --direct) direct=1; shift ;;
    --first) first=1; shift ;;
    --queue) shift ;; # What happens anyway.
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
# shellcheck source=../.github/queue/rules.sh
. .github/queue/rules.sh
fetch_main
if [ -n "$mac" ]; then
  why=$(mac_problem "$mac" "$head")
  [ -z "$why" ] || stop "$why"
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
      dep=$(grep -lE "^ *name: \"$name\"" -- */*/package.blood */package.blood | head -1 || true)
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
    all=$(packages "origin/main...$head" | grep -vE '^(native|app|program|tests)' || true)
    say "the native libraries don't build here, so testing only: ${all:-nothing}"
    # shellcheck disable=SC2086
    if [ -n "$all" ]; then blood test $all || stop "tests fail with the newest main merged in"; fi
  fi
}
# linux COMMIT: waits for every check that isn't on macOS. Fails unless Linux passed and none failed.
linux() {
  local end=$((SECONDS + 3600)) state
  while [ $SECONDS -lt $end ]; do
    state=$(linux_state "$1")
    case "$state" in green) return 0 ;; red) checks "$1" >&2; return 1 ;; esac
    sleep 10
  done
  say "Linux took longer than an hour"
  return 1
}
# Waits until the branch has every pass it needs.
passes() {
  local end=$((SECONDS + 3600)) state
  say "waiting for CI on #$number"
  linux "$head" || stop "Linux is not green on #$number"
  while :; do
    state=$(macos_state "$head" "$mac")
    [ "$state" != failed ] || stop "a macOS job failed on #$number, and macOS has not passed since"
    if [ "$state" = passed ] || ! needs_mac "$head"; then break; fi
    [ $SECONDS -lt $end ] || stop "no macOS result after an hour. Ask for a run on the Mac, or run this again: the job keeps its place"
    sleep 20
  done
}
# Gets in line and starts the queue. A round that is under way goes on, and one more waits behind it.
join() {
  gh api "$api/issues/$number/labels" -f 'labels[]=queue' --silent
  gh api "$api/actions/workflows/queue.yml/dispatches" -f ref=main --silent
}
# The queue lives on GitHub. This joins it and waits for the outcome.
queue() {
  local pr state idle=0 kicked='' runs body ahead told='' merged
  ! changes_queue "$head" || stop "this changes .github or tools/merge.sh, which the queue doesn't take. The design thread reads it and merges it"
  if [ -z "$(tests_for "origin/main...$head")" ]; then
    linux "$head" || stop "the checks of #$number are not green"
    merged=$(merge "$number" "$head" "$method") || stop "GitHub refused the merge. Look at the pull request, it may conflict with main"
    say "#$number changes nothing that the tests cover and is merged as ${merged:0:8}"
    exit 0
  fi
  if [ -n "$first" ]; then gh api "$api/issues/$number/labels" -f 'labels[]=first' --silent; fi
  passes
  if [ -n "$mac" ]; then
    body=$(gh api "$api/pulls/$number" -q '.body // ""')
    if ! grep -qF "macOS: passed on Sam's Mac at $mac" <<< "$body"; then
      gh api -X PATCH "$api/pulls/$number" -f body="$body"$'\n\n'"macOS: passed on Sam's Mac at $mac." --silent
    fi
  fi
  if [ $method = squash ]; then gh api "$api/issues/$number/labels" -f 'labels[]=squash' --silent; fi
  join
  say "#$number is in line"
  while :; do
    sleep 15
    pr=$(gh api "$api/pulls/$number" 2> /dev/null) || continue
    state=$(jq -r 'if .merged then "merged" elif .state != "open" then "closed" elif [.labels[].name] | index("queue") then "waiting" else "dropped" end' <<< "$pr")
    case "$state" in
      merged) say "#$number is merged as $(jq -r '.merge_commit_sha[:8]' <<< "$pr")"; exit 0 ;;
      closed) stop "#$number was closed" ;;
      dropped) stop "the queue dropped #$number: $(gh api "$api/commits/$head/statuses" -q '[.[] | select(.context == "queue")][0].description // "someone removed the label"')" ;;
    esac
    # Still waiting is fine while the queue works. When no run is left, start one, once.
    runs=$(gh api "$api/actions/workflows/queue.yml/runs?per_page=30" -q '[.workflow_runs[] | select(.status != "completed")] | length' 2> /dev/null) || continue
    if [ "$runs" -gt 0 ]; then idle=0; continue; fi
    ahead=$(goes_first 2> /dev/null) || continue
    if [ -n "$ahead" ] && [ "$ahead" != "$number" ]; then
      [ "$told" = "$ahead" ] || say "#$ahead goes first, so #$number waits for it"
      told=$ahead idle=0
      continue
    fi
    idle=$((idle + 1))
    if [ $idle -lt 4 ]; then continue; fi
    [ -z "$kicked" ] || stop "the queue is broken: #$number waits and nothing runs. Tell the coordinator, who can allow --direct. See https://github.com/$repo/actions/workflows/queue.yml"
    say "the queue stands still, so starting it again"
    gh api -X DELETE "$api/issues/$number/labels/queue" --silent
    join
    kicked=1 idle=0
  done
}

! holds_packages "$head" || stop "$packages_help"
git push -q origin "$head:refs/heads/$branch"
[ -n "$direct" ] || queue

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

passes

merged=''
for _ in 1 2 3 4 5 6 7 8; do
  tested=$(git rev-parse origin/main)
  fetch_main
  if [ "$tested" != "$(git rev-parse origin/main)" ]; then
    say "main moved, so checking the new combination"
    news=$(packages "$tested..origin/main")
    combine
    if grep -qxF -f <(reach) <<< "$news"; then tests; fi
    continue
  fi
  [ "$(macos_state "$head" "$mac")" != failed ] || stop "a macOS job failed on #$number, and macOS has not passed since"
  if merged=$(merge "$number" "$head" "$method" "$mac"); then break; fi
  merged=''
done
[ -n "$merged" ] || stop "GitHub refused the merge, or main moved too often. Run this again"
say "#$number is merged as ${merged:0:8}. Waiting for Linux on main"
linux "$merged" || stop "main is red after your merge. You post the only fix, now. Others wait for it"
say "main is green"
exit 0
}
