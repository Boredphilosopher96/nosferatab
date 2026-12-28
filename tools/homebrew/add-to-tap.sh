#!/usr/bin/env bash
# Puts the formula of a published Nosferatab release into the tap, and touches no other file there: it writes one
# file through GitHub's API, as one commit. No clone, no push. Look at the tap first:
#
#   tools/homebrew/add-to-tap.sh 0.1.0          shows the tap's files, its README and what would be written
#   tools/homebrew/add-to-tap.sh 0.1.0 --write  writes it
set -euo pipefail
version=${1:?name the version} tap=Boredphilosopher96/homebrew-tap
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
gh release download "v$version" --repo Boredphilosopher96/nosferatab --pattern nosferatab.rb --dir "$work"
grep -q "^  version \"$version\"$" "$work/nosferatab.rb" || { echo "STOP: that formula isn't for $version"; exit 1; }

branch=$(gh api "repos/$tap" --jq .default_branch)
files=$(gh api "repos/$tap/git/trees/$branch?recursive=1" --jq '.tree[] | select(.type == "blob") | .path')
echo "== files on $branch"; echo "$files"
# Homebrew reads only the first of these folders that exists.
if grep -q '^Formula/' <<< "$files"; then to=Formula/nosferatab.rb
elif grep -q '^HomebrewFormula/' <<< "$files"; then to=HomebrewFormula/nosferatab.rb
elif grep -q '^[^/]*\.rb$' <<< "$files"; then to=nosferatab.rb
else to=Formula/nosferatab.rb; fi
old=$(gh api "repos/$tap/contents/$to?ref=$branch" --jq .sha 2>/dev/null) || old=
echo "== would write $to ($([ -n "$old" ] && echo "replaces our older one" || echo new)):"; cat "$work/nosferatab.rb"
if [ "${2:-}" != --write ]; then
  echo "== README"; gh api "repos/$tap/readme" -H 'Accept: application/vnd.github.raw' || true
  echo "== nothing was written"; exit 0
fi
gh api -X PUT "repos/$tap/contents/$to" -f message="nosferatab $version" -f branch="$branch" \
  -f content="$(base64 < "$work/nosferatab.rb" | tr -d '\n')" ${old:+-f sha="$old"} --jq '.commit.html_url'
