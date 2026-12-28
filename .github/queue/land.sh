#!/usr/bin/env bash
# Merges the part of the batch that passed. This is the only job that may write to main. It runs from
# main, runs no code of any pull request, and learns the test results from GitHub, not from the tests.
# Outputs: landed [n], drops [{n, sha, why}], retry (whether to go on although nothing landed).
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
api="repos/$GITHUB_REPOSITORY"
# shellcheck source=rules.sh
. .github/queue/rules.sh

landed='[]' drops='[]' retry=false
finish() {
  { echo "landed=$landed"; echo "drops=$drops"; echo "retry=$retry"; } >> "$GITHUB_OUTPUT"
}
trap finish EXIT
drop() {
  echo "dropping the pull request at place $1: $2"
  drops=$(jq -c --argjson item "$(jq -c ".[$1]" <<< "$BATCH")" --arg why "$2" '. + [{n: $item.n, sha: $item.sha, why: $why}]' <<< "$drops")
}

first=$(goes_first)
if [ -n "$first" ] && ! jq -e --argjson n "$first" 'any(.[]; .n == $n)' <<< "$BATCH" > /dev/null; then
  echo "#$first goes first, so this batch stays in line"
  retry=true
  exit 0
fi

results=$(gh api --paginate "$api/actions/runs/$GITHUB_RUN_ID/attempts/$GITHUB_RUN_ATTEMPT/jobs?per_page=100" -q '.jobs[] | [.name, .conclusion // "-"] | @tsv')
result() { awk -F'\t' -v name="$1" '$1 == name { print $2 }' <<< "$results"; }
count=$(jq length <<< "$BATCH")
good=0
case "$(result "queue: all")" in
  success) good=$count ;;
  failure)
    # Everything together failed. Find the first place where it goes wrong.
    if [ "$(result "queue: first 0")" = failure ]; then
      for i in $(seq 0 $((count - 1))); do drop "$i" "main itself fails its tests, so nothing can land"; done
      exit 0
    fi
    for i in $(seq 1 "$count"); do
      case "$(result "queue: first $i")" in
        success) good=$i ;;
        failure) drop $((i - 1)) "tests fail with it: $GITHUB_SERVER_URL/$GITHUB_REPOSITORY/actions/runs/$GITHUB_RUN_ID"; break ;;
        *) echo "no result for the first $i"; break ;;
      esac
    done ;;
  *) echo "the tests were cancelled or never ran" ;;
esac
echo "landing $good of $count"

git update-ref refs/remotes/origin/main "$BASE"
mapfile -t trees < <(.github/queue/combine.sh "$BASE" "$BATCH" "$good")
git checkout -q "$BASE"
main=$BASE
# follow COMMIT PLACE: goes on from a main that moved, when what is left of the batch from that place on, put on top of
# it, still passes by what was tested.
follow() {
  local i new
  git fetch -q origin "$1"
  mapfile -t new < <(.github/queue/combine.sh "$1" "$(jq -c ".[$2:$good]" <<< "$BATCH")")
  git checkout -q "$BASE"
  [ ${#new[@]} = $((good - $2)) ] || return 1
  for i in "${!new[@]}"; do same_to_tests "${trees[$(($2 + i))]}" "${new[$i]}" || return 1; done
  for i in "${!new[@]}"; do trees[$2 + i]=${new[$i]}; done
  main=$1
}
for i in $(seq 0 $((good - 1))); do
  IFS=$'\t' read -r n sha method mac < <(jq -r ".[$i] | [.n, .sha, (if .squash then \"squash\" else \"merge\" end), .mac] | @tsv" <<< "$BATCH")
  # What was tested assumes everything before it, so stop at the first surprise. The rest stays in line. A merge that no
  # test covers, such as docs, is none.
  now=$(gh api "$api/git/ref/heads/main" -q .object.sha)
  if [ "$now" != "$main" ]; then
    echo "main moved to $now"
    if ! follow "$now" "$i"; then retry=true; break; fi
    echo "nothing that the tests cover changed, so the round still counts"
  fi
  pr=$(gh api "$api/pulls/$n")
  if ! jq -e --arg sha "$sha" --arg repo "$GITHUB_REPOSITORY" '.state == "open" and (.draft | not) and .head.sha == $sha
      and .head.repo.full_name == $repo and .base.ref == "main" and ([.labels[].name] | index("queue") != null)' <<< "$pr" > /dev/null; then
    echo "#$n changed since it was tested"; retry=true; break
  fi
  if [ "$(linux_state "$sha")" != green ] || [ "$(macos_state "$sha" "$mac")" = failed ]; then drop "$i" "a check failed meanwhile"; break; fi
  if ! main=$(merge "$n" "$sha" "$method" "$mac"); then drop "$i" "GitHub refused to merge it"; break; fi
  landed=$(jq -c --argjson n "$n" '. + [$n]' <<< "$landed")
  echo "#$n is in main as $main"
  git fetch -q origin "$main"
  # Someone may have merged in the same second.
  if [ "$(git rev-parse "$main^{tree}")" != "${trees[$i]}" ]; then
    if ! same_to_tests "${trees[$i]}" "$main"; then echo "::error::main at $main is not what was tested"; exit 1; fi
    if ! follow "$main" $((i + 1)); then retry=true; break; fi
  fi
done
