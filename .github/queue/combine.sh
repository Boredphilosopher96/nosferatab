#!/usr/bin/env bash
# combine.sh BASE BATCH [COUNT]: checks out BASE with the first COUNT pull requests of the batch merged in.
# Prints the tree after each one. Fails when one conflicts.
set -euo pipefail
export GIT_AUTHOR_NAME=queue GIT_AUTHOR_EMAIL=queue@localhost GIT_COMMITTER_NAME=queue GIT_COMMITTER_EMAIL=queue@localhost
git checkout -q --detach "$1"
jq -r ".[:${3:-1000}][] | [.sha, .squash] | @tsv" <<< "$2" | while IFS=$'\t' read -r sha squash; do
  git cat-file -e "$sha" 2> /dev/null || git fetch -q origin "$sha"
  git merge -q --no-ff -m "Combine $sha" "$sha" > /dev/null || { git merge --abort; exit 1; }
  # A squashed pull request leaves one commit that doesn't know the branch, as on GitHub.
  if [ "$squash" = true ]; then git reset -q --soft "$(git commit-tree -p HEAD^1 -m "Combine $sha" 'HEAD^{tree}')"; fi
  git rev-parse 'HEAD^{tree}'
done
