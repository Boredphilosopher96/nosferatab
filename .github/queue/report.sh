#!/usr/bin/env bash
# Tells dropped pull requests why, takes them out of line, and starts what comes next. Runs from main.
set -euo pipefail
api="repos/$GITHUB_REPOSITORY"
jq -rn --argjson a "${PLAN_DROPS:-[]}" --argjson b "${LAND_DROPS:-[]}" '($a + $b)[] | [.n, .sha, .why] | @tsv' | while IFS=$'\t' read -r n sha why; do
  gh api "$api/statuses/$sha" -f state=failure -f context=queue -f description="${why:0:140}" --silent
  gh api -X DELETE "$api/issues/$n/labels/queue" --silent || true
done
# Merges by a workflow don't start other workflows, so start CI for the new main here.
landed=$(jq length <<< "${LANDED:-[]}")
# It learns from which commit on everything was tested here, so that it tests nothing twice. land.sh has checked that
# main holds exactly the tested files.
if [ "$landed" -gt 0 ]; then gh api "$api/actions/workflows/ci.yml/dispatches" -f ref=main -f "inputs[tested]=$BASE" --silent; fi
# Go on when someone is still in line. After a round without any effect, stop instead of looping: whoever
# joined meanwhile has started a run already, and tools/merge.sh starts one when nothing happens.
dropped=$(jq -n --argjson b "${LAND_DROPS:-[]}" '$b | length')
if [ "$landed" -gt 0 ] || [ "$dropped" -gt 0 ] || [ "${RETRY:-false}" = true ]; then
  left=$(gh api "$api/issues?labels=queue&state=open&per_page=1" -q length)
  if [ "$left" -gt 0 ]; then gh api "$api/actions/workflows/queue.yml/dispatches" -f ref=main --silent; fi
fi
