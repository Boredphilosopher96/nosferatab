#!/usr/bin/env bash
# Decides what ci.yml runs, and writes it to its outputs:
#   code     "code", or empty when no test of a package can change its result
#   program  "program" for all that is tried with the program, "short" for the program and its costs alone, or empty
#   macos    whether macOS follows
# Expects the last two commits. A pull request is checked out as its merge, whose first parent is the base branch.
set -euo pipefail
api="repos/$GITHUB_REPOSITORY"
# shellcheck source=../../queue/rules.sh
. .github/queue/rules.sh
code='' program='' macos=false why=''

# On main: whether the merged branch had the same files, held all of main and passed.
passed_before() {
  git rev-parse -q --verify HEAD^2 > /dev/null && git diff --quiet HEAD^2 HEAD &&
    [ "$(gh api "$api/compare/$(git rev-parse HEAD^1)...$(git rev-parse HEAD^2)" -q .behind_by)" = 0 ] &&
    [ "$(linux_state "$(git rev-parse HEAD^2)")" = green ]
}
if [ "$GITHUB_EVENT_NAME" = pull_request ]; then
  # On another base than main everything is tested, because the commit also brings that branch's code, and its result
  # stays when the base changes.
  if [ "$GITHUB_BASE_REF" = main ]; then need=$(tests_for HEAD^1..HEAD); else need="code program"; fi
  # shellcheck disable=SC2154
  if [ "$MACOS_LABEL" = true ] || { [[ "$GITHUB_HEAD_REF" != train-* ]] && ! git diff --quiet HEAD^1 HEAD -- "${mac_paths[@]}" ':!native'; }; then macos=true; fi
elif [ "$GITHUB_EVENT_NAME" = schedule ]; then
  # Once a day everything, to renew the cache of Blood that pull requests start from. A main that stood still has it.
  need=''
  if [ "$(git log -1 --format=%ct)" -gt $(($(date +%s) - 90000)) ]; then need="code program"; fi
elif [ "$GITHUB_EVENT_NAME" = workflow_dispatch ] && [ -z "${TESTED:-}" ]; then
  need="code program" # Someone started it by hand, to test everything.
elif [ -n "${TESTED:-}" ] && git fetch -q --depth=1 origin "$TESTED"; then
  need=$(tests_for "$TESTED..HEAD") why="the queue tested these files"
else
  need=$(tests_for HEAD^1..HEAD)
  if passed_before; then why="these files passed as $(git rev-parse HEAD^2)"; fi
fi
# A change to CI starts no test of the browser, so at least see that its files can be read.
if ! git diff --quiet HEAD^1 HEAD -- .github tools; then
  for f in $(git ls-files '.github/*.yml'); do python3 -c 'import sys, yaml; yaml.safe_load(open(sys.argv[1]))' "$f"; done
  for f in $(git ls-files '.github/*.sh' 'tools/*.sh'); do bash -n "$f"; done
fi
case "$need" in *code*) code=code ;; esac
case "$need" in *program*) program=program ;; esac
# The same files need no second test. The program still runs on main, for its costs and for the caches of its
# half, which only main can fill.
if [ -n "$why" ]; then
  code=''
  if [ -n "$program" ]; then program=short; fi
  # The queue measured the costs, too, so that leaves the caches: these files are what they are made of.
  if [ -n "${TESTED:-}" ] && git diff --quiet "$TESTED" HEAD -- native .github/actions harness/fixtures harness/chromium.json harness/runner/lib; then program=''; fi
fi
{
  echo "code: ${code:-not needed}"
  echo "program: ${program:-not needed}"
  if [ -n "$why" ]; then echo "because $why"; fi
} | tee -a "$GITHUB_STEP_SUMMARY"
{ echo "code=$code"; echo "program=$program"; echo "macos=$macos"; } >> "$GITHUB_OUTPUT"
