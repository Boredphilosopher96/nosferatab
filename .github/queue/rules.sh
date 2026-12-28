# shellcheck shell=bash disable=SC2154
# What a pull request needs before it may be merged. tools/merge.sh and the merge queue both read this.
# Expects $api (repos/OWNER/NAME) and a clone with an up-to-date origin/main.

# A change to these needs a pass on macOS.
mac_paths=(native .github/actions/native workspace.blood tools/install-blood.sh)
mac_names="native/, .github/actions/native/, workspace.blood and tools/install-blood.sh"

needs_mac() { ! git diff --quiet "origin/main...$1" -- "${mac_paths[@]}"; }
# These decide what gets merged, so a pull request that changes them doesn't go through the queue.
changes_queue() { ! git diff --quiet "origin/main...$1" -- .github tools/merge.sh ':!.github/ISSUE_TEMPLATE' ':!.github/*.md'; }
# tests_for RANGE, or two commits or trees: which of CI's two halves a change can affect: "code" (the compiler and the tests), "program" (the
# program and all that is tried with it), both, or nothing. A file that no line here knows needs both.
tests_for() {
  local files rest
  files=$(git diff --no-renames --name-only "$@") && [ -n "$files" ] || { echo "code program"; return; }
  # Docs, skills, the website, which has a workflow of its own, CI itself, except how it builds the libraries, and tools
  # that no Linux test starts. Texts in third_party are built into the program.
  rest=$(grep -vE '^docs/|\.md$|^site/|^skills/|^\.claude-plugin/|^\.github/|^tools/([^/]*-oracle/|homebrew/|merge\.sh$|release\.sh$|sign-mac\.sh$|mac-)' <<< "$files" || true
    grep -E '^"?third_party/|^\.github/actions/native/' <<< "$files" || true)
  [ -n "$rest" ] || return 0
  # No test of a package reads these, except the fonts of the fixtures and the agent's pages.
  if grep -qvE '^(harness|examples|tools)/' <<< "$rest" ||
    grep -qE '\.blood$|^harness/(fixtures/assets|agent/pages)/|^tools/install-blood\.sh$' <<< "$rest"; then echo code; fi
  if grep -qvE '^tests/' <<< "$rest"; then echo program; fi
}
# same_to_tests A B: whether what passed on one commit or tree also passes on the other, because they differ only in
# files that no test covers. The steps of the tests themselves must be the same. A commit that is missing isn't the same.
same_to_tests() {
  git diff --quiet "$1" "$2" 2> /dev/null ||
    { git diff --quiet "$1" "$2" -- .github/actions .github/queue 2> /dev/null && [ -z "$(tests_for "$1" "$2")" ]; }
}
# Whether any commit that is new to main holds installed npm packages, also one that a later commit takes
# back. Main's history was rewritten on 2026-12-26 to lose some, and an old commit would bring them back.
holds_packages() { grep -qE ' (.*/)?node_modules(/|$)' <(git rev-list --objects "$1" ^origin/main); }
packages_help="a commit of it holds node_modules, perhaps one from before the history was cleaned. Rebase onto the new main instead of merging the old one"
# own_change COMMIT CONTEXT: what the branch itself changes in mac_paths up to a commit, with that many
# unchanged lines around each change. It leaves out line numbers, which move when main changes the same
# file. Without unchanged lines, it keeps the name of the function that git prints next to the numbers.
own_change() {
  git diff --no-ext-diff --no-color --binary -U"$2" "origin/main...$1" -- "${mac_paths[@]}" \
    | if [ "$2" = 0 ]; then sed -E '/^index /d; s/^@@ [^@]* @@/@@/'; else sed '/^index /d; s/^@@ .*/@@/'; fi
}
# same_change MAC HEAD: whether the branch's own change to mac_paths is the same at both commits.
same_change() {
  if git diff --quiet "$1" "$2" -- "${mac_paths[@]}"; then return 0; fi
  if cmp -s <(own_change "$1" 3) <(own_change "$2" 3); then return 0; fi
  # Main may have changed lines next to the branch's own. Then only the branch's lines have to match,
  # and it must not have touched these files itself since, because moving a line would not show.
  [ -z "$(git rev-list --no-merges "$2" "^$1" ^origin/main -- "${mac_paths[@]}")" ] \
    && cmp -s <(own_change "$1" 0) <(own_change "$2" 0)
}
# mac_problem MAC HEAD: says why a pass on Sam's Mac at commit MAC doesn't count for HEAD, or nothing.
mac_problem() {
  if [ "$1" = "$2" ]; then return; fi
  if ! git merge-base --is-ancestor "$1" "$2" 2> /dev/null; then
    echo "the Mac tested $1, which is not a commit of this branch"
  elif git merge-base --is-ancestor "$1" origin/main; then
    echo "the Mac tested $1, which is main, not this branch"
  elif ! same_change "$1" "$2"; then
    echo "the Mac tested $1, but since then the branch changed what it does in $mac_names"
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
    if grep -qE $'^(macos / )?macos-arm64\tcompleted\tsuccess$' <<< "$runs"; then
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
    printf " The merged commit is %s, which was not tested there. The branch's own change to %s is identical in both." "$2" "$mac_names"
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

# The pull request that goes before all others: the open one that got the label "first" before any
# other. While its tests still run, nothing lands, so that nothing can get in its way. This ends after an
# hour or when Linux fails on it, so that nobody waits for a pull request that can't land.
goes_first() {
  local n at sha
  for n in $(gh api "$api/issues?labels=first&state=open&per_page=100" -q '.[] | select(.pull_request) | .number'); do
    at=$(gh api --paginate "$api/issues/$n/events?per_page=100" -q '.[] | select(.event == "labeled" and .label.name == "first") | .created_at' | tail -1)
    if [[ "$at" < "$(date -u -d '1 hour ago' +%FT%TZ 2> /dev/null || date -u -v-1H +%FT%TZ)" ]]; then continue; fi
    sha=$(gh api "$api/pulls/$n" -q .head.sha)
    if [ "$(linux_state "$sha")" != red ]; then printf '%s\t%s\n' "$at" "$n"; fi
  done | sort | head -1 | cut -f2
}
