#!/usr/bin/env bash
# Publishes a release from an archive that a Mac built, with gh, for when GitHub has no Mac free. It does what the job
# "publish" of .github/workflows/release.yml does. It refuses a version that exists, and an archive whose program
# differs from the commit that gets the tag. Without --write it only checks. See docs/releasing.md.
#
#   tools/homebrew/publish.sh ARCHIVE TAGGED-COMMIT [--write]
set -euo pipefail
archive=${1:?name the archive} tagged=${2:?name the full commit for the tag} write=${3:-}
repo=Boredphilosopher96/nosferatab
archive=$(cd "$(dirname "$archive")" && pwd)/$(basename "$archive")
stop() { echo "publish: $*" >&2; exit 1; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git clone -q "https://github.com/$repo" "$work/repo"
built=$(tar -xOzf "$archive" "$(basename "$archive" .tar.gz)/SOURCE.txt" | sed -n 's/^Nosferatab .*, built from commit \([0-9a-f]*\)\.$/\1/p')
[ -n "$built" ] || stop "SOURCE.txt doesn't name a clean commit"
cd "$work/repo"
git checkout -q "$tagged"
git merge-base --is-ancestor "$tagged" origin/main || stop "$tagged isn't on main"
git diff --stat "$built" "$tagged"
git diff --quiet "$built" "$tagged" -- . ':!harness' ':!docs' ':!site' ':!*.md' || stop "the program differs between $built and $tagged"
version=$(sed -n 's/^pub const VERSION: str = "\(.*\)"$/\1/p' app/run.blood)
name=nosferatab-$version-macos-arm64.tar.gz
mkdir "$work/release"
cp "$archive" "$work/release/$name"
(cd "$work/release" && shasum -a 256 "$name" > "$name.sha256")
tools/homebrew/formula.sh "$work/release/$name" > "$work/release/nosferatab.rb"
git archive --format=tar.gz --prefix="nosferatab-$version/" -o "$work/release/nosferatab-$version-source.tar.gz" "$tagged"
tools/release-notes.sh "$version" > "$work/notes.md"
ls -l "$work/release"
cat "$work/release/nosferatab.rb" "$work/notes.md"
! gh api "repos/$repo/releases/tags/v$version" >/dev/null 2>&1 || stop "v$version exists"
[ "$write" = --write ] || { echo "publish: all checked, nothing published"; exit 0; }
gh release create "v$version" --repo "$repo" --target "$tagged" --title "Nosferatab $version" --notes-file "$work/notes.md" "$work"/release/*
