#!/usr/bin/env bash
# Chooses the next batch. Runs from main with a token that can only read, and runs no code of any pull
# request. Outputs: base, batch [{n, sha, squash, mac, tested}], count, prefixes [0..count] and
# drops [{n, sha, why}].
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
api="repos/$GITHUB_REPOSITORY"
# shellcheck source=rules.sh
. .github/queue/rules.sh
limit=8

base=$(git rev-parse HEAD)
git update-ref refs/remotes/origin/main "$base"
batch='[]' drops='[]'
drop() { echo "#$1: $3"; drops=$(jq -c --argjson n "$1" --arg sha "$2" --arg why "$3" '. + [{n: $n, sha: $sha, why: $why}]' <<< "$drops"); }

# tested COMMIT: what the green run of a pull request had checked out, its merge with the main of that moment.
# ci.yml leaves that commit's name behind. Prints nothing when it isn't known, and then the queue tests everything.
tested() {
  local run
  run=$(gh api "$api/actions/workflows/ci.yml/runs?head_sha=$1&event=pull_request&per_page=100" \
    -q '[.workflow_runs[]] | max_by(.id) | select(.conclusion == "success") | .id') || return 0
  [ -z "$run" ] || gh api "$api/actions/runs/$run/artifacts" -q '[.artifacts[].name | select(test("^passed-[0-9a-f]{40}$"))][0] // "" | ltrimstr("passed-")' || true
}

# Who set the label and when, oldest first.
line=$(for n in $(gh api --paginate "$api/issues?labels=queue&state=open&per_page=100" -q '.[] | select(.pull_request) | .number'); do
  gh api --paginate "$api/issues/$n/events?per_page=100" \
    -q ".[] | select(.event == \"labeled\" and .label.name == \"queue\") | [.created_at, $n, .actor.login] | @tsv" | tail -1
done | sort)
echo "in line:"; echo "$line"
first=$(goes_first)
if [ -n "$first" ]; then
  echo "#$first goes first, so nobody else lands before it"
  line=$(awk -F'\t' -v n="$first" '$2 == n' <<< "$line")
fi

while IFS=$'\t' read -r _ n actor; do
  [ -n "$n" ] || continue
  pr=$(gh api "$api/pulls/$n")
  sha=$(jq -r .head.sha <<< "$pr")
  if [ "$(jq -r '.head.repo.full_name // ""' <<< "$pr")" != "$GITHUB_REPOSITORY" ]; then drop "$n" "$sha" "it comes from a fork"; continue; fi
  case "$(gh api "$api/collaborators/$actor/permission" -q .permission)" in
    admin | write) ;;
    *) drop "$n" "$sha" "the label was set by an account without write access"; continue ;;
  esac
  if [ "$(jq -r .base.ref <<< "$pr")" != main ]; then drop "$n" "$sha" "it is not meant for main"; continue; fi
  if [ "$(jq -r .draft <<< "$pr")" = true ]; then drop "$n" "$sha" "it is a draft"; continue; fi
  git fetch -q origin "$sha"
  if git merge-base --is-ancestor "$sha" "$base"; then drop "$n" "$sha" "main already has all of it"; continue; fi
  if changes_queue "$sha"; then drop "$n" "$sha" "it changes .github or tools/merge.sh, which the design thread merges by hand"; continue; fi
  if holds_packages "$sha"; then drop "$n" "$sha" "$packages_help"; continue; fi
  if [ "$(linux_state "$sha")" != green ]; then drop "$n" "$sha" "Linux is not green on its newest commit"; continue; fi
  mac=$(jq -r '.body // ""' <<< "$pr" | tr -d '\r' | { grep -oE "^macOS: passed on Sam's Mac at [0-9a-f]{40}" || true; } | tail -1 | grep -oE '[0-9a-f]{40}$' || true)
  if [ -n "$mac" ] && [ -n "$(mac_problem "$mac" "$sha")" ]; then mac=; fi
  state=$(macos_state "$sha" "$mac")
  if [ "$state" = failed ]; then drop "$n" "$sha" "a macOS job failed, and macOS has not passed since"; continue; fi
  if needs_mac "$sha" && [ "$state" != passed ]; then drop "$n" "$sha" "it needs a pass on macOS"; continue; fi

  if [ "$(jq length <<< "$batch")" -ge $limit ]; then break; fi # The rest stays in line.
  next=$(jq -c --argjson n "$n" --arg sha "$sha" --arg mac "$mac" --arg tested "$(tested "$sha")" --argjson squash "$(jq '[.labels[].name] | index("squash") != null' <<< "$pr")" \
    '. + [{n: $n, sha: $sha, squash: $squash, mac: $mac, tested: $tested}]' <<< "$batch")
  if .github/queue/combine.sh "$base" "$next" > /dev/null; then
    batch=$next
  elif .github/queue/combine.sh "$base" "$(jq -c '.[-1:]' <<< "$next")" > /dev/null; then
    echo "#$n conflicts with others in this batch, so it waits for the next round"
  else
    drop "$n" "$sha" "it conflicts with main"
  fi
  git checkout -q "$base"
done <<< "$line"

echo "batch: $batch"
{
  echo "base=$base"
  echo "batch=$batch"
  echo "count=$(jq length <<< "$batch")"
  echo "prefixes=$(jq -c '[range(length + 1)]' <<< "$batch")"
  echo "drops=$drops"
} >> "$GITHUB_OUTPUT"
