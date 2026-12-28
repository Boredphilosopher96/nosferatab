#!/usr/bin/env bash
# Prints the Homebrew formula of a release.
#
#   tools/homebrew/formula.sh [--linux ARCHIVE] ARCHIVE [URL [VERSION]] > Formula/nosferatab.rb
#
# The archives are what tools/release.sh made on Linux and on a Mac. Without the first, the formula is for Macs only.
# URL is where people get the second, by default from the release of its version on GitHub. VERSION is only for tests,
# which need an older one to upgrade from.
#
# It is a formula and not a cask on purpose. Homebrew marks what a cask downloads, so that macOS asks Apple about it,
# and refuses a program that Apple hasn't checked. It doesn't mark what a formula downloads, but compares its checksum.
set -euo pipefail
linux=
if [ "${1:-}" = --linux ]; then linux=${2:?name the archive}; shift 2; fi
archive=${1:?name the archive}
file=$(basename "$archive")
version=${file#nosferatab-} version=${version%-macos-arm64.tar.gz}
[ "$file" = "nosferatab-$version-macos-arm64.tar.gz" ] || { echo "formula.sh: $file isn't a release for macOS" >&2; exit 1; }
from=https://github.com/Boredphilosopher96/nosferatab/releases/download/v$version
sum() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d ' ' -f 1; }
fill=(-e "s|@URL@|${2:-$from/$file}|" -e "s|@VERSION@|${3:-$version}|" -e "s|@SHA256@|$(sum "$archive")|")
if [ -z "$linux" ]; then
  fill+=(-e '/^  on_linux do$/,/^$/d')
else
  file=$(basename "$linux")
  [ "$file" = "nosferatab-$version-linux-x64.tar.gz" ] || { echo "formula.sh: $file isn't $version for Linux" >&2; exit 1; }
  fill+=(-e "s|@LINUX_URL@|$from/$file|" -e "s|@LINUX_SHA256@|$(sum "$linux")|")
fi
sed "${fill[@]}" "$(dirname "$0")/nosferatab.rb.in"
