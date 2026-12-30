#!/usr/bin/env bash
# Publishes a release from archives that tools/release.sh built on a Mac and on Linux, with gh, for when GitHub has no
# Mac free. It does what the job "publish" of .github/workflows/release.yml does. It refuses a version that exists, and an
# archive whose program differs from the commit that gets the tag. Without --write it only checks. See docs/releasing.md.
#
#   tools/homebrew/publish.sh --linux LINUX-ARCHIVE LINUX-ARM-ARCHIVE MAC-ARCHIVE TAGGED-COMMIT [--write]
set -euo pipefail
[ "${1:-}" = --linux ] || { sed -n '/^#   /s/^# *//p' "$0" >&2; exit 2; }
linux=$(cd "$(dirname "${2:?name the archive for Linux}")" && pwd)/$(basename "$2")
arm=$(cd "$(dirname "${3:?name the archive for Linux on ARM}")" && pwd)/$(basename "$3"); shift 3
archive=${1:?name the archive for Macs} tagged=${2:?name the full commit for the tag} write=${3:-}
repo=Boredphilosopher96/nosferatab
archive=$(cd "$(dirname "$archive")" && pwd)/$(basename "$archive")
stop() { echo "publish: $*" >&2; exit 1; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git clone -q "https://github.com/$repo" "$work/repo"
cd "$work/repo"
git checkout -q "$tagged"
git merge-base --is-ancestor "$tagged" origin/main || stop "$tagged isn't on main"
version=$(sed -n 's/^pub const VERSION: str = "\(.*\)"$/\1/p' app/run.blood)
mkdir "$work/release"
add() { # archive, system
  local name=nosferatab-$version-$2.tar.gz built
  [ "$(basename "$1")" = "$name" ] || stop "$1 isn't $name"
  built=$(tar -xOzf "$1" "${name%.tar.gz}/SOURCE.txt" | sed -n 's/^Nosferatab .*, built from commit \([0-9a-f]*\)\.$/\1/p')
  [ -n "$built" ] || stop "SOURCE.txt in $name doesn't name a clean commit"
  git diff --stat "$built" "$tagged"
  # None of these goes into the program. .github/actions/native does, since it builds the libraries.
  git diff --quiet "$built" "$tagged" -- . ':!harness' ':!docs' ':!site' ':!*.md' ':!tools/homebrew' ':!.github/workflows' ':!.github/queue' ':!.github/actions/test' || stop "the program for $2 differs between $built and $tagged"
  cp "$1" "$work/release/$name"
  (cd "$work/release" && shasum -a 256 "$name" > "$name.sha256")
}
add "$archive" macos-arm64
add "$linux" linux-x64
add "$arm" linux-arm64
tools/homebrew/formula.sh --linux "$work/release/$(basename "$linux")" "$work/release/$(basename "$arm")" "$work/release/$(basename "$archive")" > "$work/release/nosferatab.rb"
# As in the workflow, under names that stay the same.
cp "$linux" "$work/release/nosferatab-linux-x86_64.tar.gz"
cp "$arm" "$work/release/nosferatab-linux-aarch64.tar.gz"
(cd "$work/release" && for f in nosferatab-linux-*.tar.gz; do shasum -a 256 "$f" > "$f.sha256"; done)
git archive --format=tar.gz --prefix="nosferatab-$version/" -o "$work/release/nosferatab-$version-source.tar.gz" "$tagged"
tools/release-notes.sh "$version" > "$work/notes.md"
ls -l "$work/release"
cat "$work/release/nosferatab.rb" "$work/notes.md"
! gh api "repos/$repo/releases/tags/v$version" >/dev/null 2>&1 || stop "v$version exists"
[ "$write" = --write ] || { echo "publish: all checked, nothing published"; exit 0; }
gh release create "v$version" --repo "$repo" --target "$tagged" --title "Nosferatab $version" --notes-file "$work/notes.md" "$work"/release/*
