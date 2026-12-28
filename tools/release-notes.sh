#!/usr/bin/env bash
# Prints what CHANGELOG.md says about a version, and fails if it says nothing.
#
#   tools/release-notes.sh 0.1.0
set -euo pipefail
notes=$(awk -v want="## $1" '$0 == want { on = 1; next } /^## / { on = 0 } on' "$(dirname "$0")/../CHANGELOG.md")
[ -n "$notes" ] || { echo "release-notes: CHANGELOG.md has no \"## $1\"" >&2; exit 1; }
printf '%s\n' "$notes" | sed '/./,$!d'
