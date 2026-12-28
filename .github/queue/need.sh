#!/usr/bin/env bash
# need.sh BASE BATCH [COUNT]: what to test on the combination that combine.sh has checked out. Outputs for the action
# test: part, which can also be "none".
set -euo pipefail
# shellcheck source=rules.sh
. .github/queue/rules.sh
need=$(tests_for "$1..HEAD")
case "$(tr '\n' ' ' <<< "$need")" in
  *code*program*) part='' ;;
  *code*) part=code ;;
  *program*) part=program ;;
  *) part=none ;;
esac
# When the last pull request holds main and all before it, its own green run had the very same files.
last=$(jq -r ".[:${3:-1000}] | last | .sha // empty" <<< "$2")
if [ -n "$last" ] && git merge-base --is-ancestor "$1" "$last" && git diff --quiet "$last" HEAD; then
  echo "tested before as $last"
  part=none
fi
echo "part: ${part:-everything}"
echo "part=$part" >> "$GITHUB_OUTPUT"
