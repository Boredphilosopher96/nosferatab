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
# The last pull request's own green run had these files already, unless main or the batch brings more that tests cover.
# It didn't measure what they cost.
last=$(jq -r ".[:${3:-1000}] | last | .tested // empty" <<< "$2")
if [ -n "$last" ] && git fetch -q --depth=1 origin "$last" && same_to_tests "$last" HEAD; then
  echo "tested before as $last"
  if [ $cost = true ]; then part=short; else part=none; fi
fi
echo "part: ${part:-everything}, cost: $cost"
{ echo "part=$part"; echo "cost=$cost"; } >> "$GITHUB_OUTPUT"
