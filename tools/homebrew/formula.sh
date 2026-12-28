#!/usr/bin/env bash
# Prints the Homebrew formula of a release.
#
#   tools/homebrew/formula.sh ARCHIVE [URL [VERSION]] > Formula/nosferatab.rb
#
# ARCHIVE is what tools/release.sh made on a Mac. URL is where people get it, by default from the release of its
# version on GitHub. VERSION is only for tests, which need an older one to upgrade from.
#
# It is a formula and not a cask on purpose. Homebrew marks what a cask downloads, so that macOS asks Apple about it,
# and refuses a program that Apple hasn't checked. It doesn't mark what a formula downloads, but compares its checksum.
set -euo pipefail
archive=${1:?name the archive}
file=$(basename "$archive")
version=${file#nosferatab-} version=${version%-macos-arm64.tar.gz}
[ "$file" = "nosferatab-$version-macos-arm64.tar.gz" ] || { echo "formula.sh: $file isn't a release for macOS" >&2; exit 1; }
url=${2:-https://github.com/Boredphilosopher96/nosferatab/releases/download/v$version/$file}
if command -v sha256sum >/dev/null; then sum=$(sha256sum "$archive"); else sum=$(shasum -a 256 "$archive"); fi
sed -e "s|@URL@|$url|" -e "s|@VERSION@|${3:-$version}|" -e "s|@SHA256@|${sum%% *}|" "$(dirname "$0")/nosferatab.rb.in"
