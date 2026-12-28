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
# The last pull request's own green run had these files already, unless main or the batch brings more that tests cover.
last=$(jq -r ".[:${3:-1000}] | last | .tested // empty" <<< "$2")
if [ -n "$last" ] && git fetch -q --depth=1 origin "$last" && same_to_tests "$last" HEAD; then
  echo "tested before as $last"
  part=none
fi
echo "part: ${part:-everything}"
echo "part=$part" >> "$GITHUB_OUTPUT"
