#!/usr/bin/env bash
# need.sh BASE BATCH [COUNT]: what to test on the combination that combine.sh has checked out. Outputs for the action
# test: part, which can also be "none", and cost.
set -euo pipefail
# shellcheck source=rules.sh
. .github/queue/rules.sh
need=$(tests_for "$1..HEAD") cost=false
case "$(tr '\n' ' ' <<< "$need")" in
  *code*program*) part='' ;;
  *code*) part=code ;;
  *program*) part=program ;;
  *) part=none ;;
esac
if [[ "$need" == *program* ]]; then cost=true; fi
# When the last pull request holds main and all before it, its own green run had the very same files.
last=$(jq -r ".[:${3:-1000}] | last | .sha // empty" <<< "$2")
if [ -n "$last" ] && git merge-base --is-ancestor "$1" "$last" && git diff --quiet "$last" HEAD; then
  echo "tested before as $last"
  if [ $cost = true ]; then part=short; else part=none; fi
fi
echo "part: ${part:-everything}, cost: $cost"
{ echo "part=$part"; echo "cost=$cost"; } >> "$GITHUB_OUTPUT"
