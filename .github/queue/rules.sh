# shellcheck shell=bash disable=SC2154
# What a pull request needs before it may be merged. tools/merge.sh and the merge queue both read this.
# Expects $api (repos/OWNER/NAME) and a clone with an up-to-date origin/main.

# A change to these needs a pass on macOS.
mac_paths=(native .github workspace.blood tools/install-blood.sh)

needs_mac() { ! git diff --quiet "origin/main...$1" -- "${mac_paths[@]}"; }
# These decide what gets merged, so a pull request that changes them doesn't go through the queue.
changes_queue() { ! git diff --quiet "origin/main...$1" -- .github tools/merge.sh; }
# own_change COMMIT: what the branch itself changes in mac_paths up to a commit, without line numbers,
# which move when main changes the same file.
own_change() {
  git diff --no-ext-diff --no-color --binary "origin/main...$1" -- "${mac_paths[@]}" | sed '/^index /d; s/^@@ .*/@@/'
}
# mac_problem MAC HEAD: says why a pass on Sam's Mac at commit MAC doesn't count for HEAD, or nothing.
mac_problem() {
  if [ "$1" = "$2" ]; then return; fi
  if ! git merge-base --is-ancestor "$1" "$2" 2> /dev/null; then
    echo "the Mac tested $1, which is not a commit of this branch"
  elif git merge-base --is-ancestor "$1" origin/main; then
    echo "the Mac tested $1, which is main, not this branch"
  elif git diff --quiet "$1" "$2" -- "${mac_paths[@]}"; then
    # The same files, so the same change. With two merge bases, own_change could say otherwise.
    return
  elif ! cmp -s <(own_change "$1") <(own_change "$2"); then
    echo "the Mac tested $1, but since then the branch changed what it does in: ${mac_paths[*]}"
  fi
}
# checks COMMIT: the newest run of each check, as NAME STATUS CONCLUSION, without the queue's own jobs.
# A skipped run counts only when there is no other, because setting a label or closing starts one.
checks() {
  gh api "$api/commits/$1/check-runs?per_page=100" \
    -q '.check_runs | group_by(.name)[] | max_by([.conclusion != "skipped", .id]) | [.name, .status, .conclusion // "-"] | @tsv' \
    | grep -v '^queue' || true
}
# linux_state COMMIT: green, red or open. It covers every check that isn't on macOS.
linux_state() {
  local runs
  runs=$(checks "$1" | grep -vi macos || true)
  if ! grep -q $'^linux-x64\tcompleted' <<< "$runs" || grep -qv $'\tcompleted\t' <<< "$runs"; then echo open
  elif grep -qvE $'\t(success|skipped|neutral)$' <<< "$runs"; then echo red
  elif grep -q $'^linux-x64\tcompleted\tsuccess$' <<< "$runs"; then echo green
  else echo red; fi
}
# macos_state HEAD [MAC]: failed, passed or open. MAC is a commit that passed on Sam's Mac and counts for
# HEAD. A job that failed counts until macOS passes on that commit or a newer one.
macos_state() {
  local commit runs
  for commit in $(git rev-list --first-parent -n 20 "$1" ^origin/main); do
    runs=$(checks "$commit" | grep -i macos || true)
    if grep -qE $'\t(failure|timed_out|startup_failure|action_required)$' <<< "$runs"; then echo failed; return; fi
    if [ "$commit" = "${2:-}" ]; then break; fi
    if grep -q $'^macos-arm64\tcompleted\tsuccess$' <<< "$runs"; then
      if [ "$commit" = "$1" ]; then echo passed; return; fi
      break
    fi
  done
  if [ -n "${2:-}" ]; then echo passed; else echo open; fi
}
# mac_note MAC HEAD: the line in the merge message.
mac_note() {
  printf "macOS: passed on Sam's Mac at %s." "$1"
  if [ "$1" != "$2" ]; then
    printf " The merged commit is %s, which was not tested there. The branch's own change to %s is identical in both." "$2" "${mac_paths[*]}"
  fi
}
# merge NUMBER HEAD METHOD [MAC]: merges on GitHub and prints the new commit of main. GitHub needs a
# moment to notice a push to main or to the branch, and refuses until then.
merge() {
  local body=() text i sha
  if [ -n "${4:-}" ]; then
    if [ "$3" = squash ]; then text=$(git log --reverse --no-merges --format='* %B' "origin/main..$2"); else text=$(gh api "$api/pulls/$1" -q .title); fi
    body=(-f "commit_message=$text"$'\n\n'"$(mac_note "$4" "$2")")
  fi
  for i in 1 2 3 4 5 6 7 8; do
    if sha=$(gh api -X PUT "$api/pulls/$1/merge" -f merge_method="$3" -f sha="$2" ${body[@]+"${body[@]}"} -q .sha); then echo "$sha"; return; fi
    sleep $((i * 2))
  done
  return 1
}
