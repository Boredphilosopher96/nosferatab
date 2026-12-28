#!/usr/bin/env bash
# Prints the Homebrew formula of a release.
#
#   tools/homebrew/formula.sh [--linux ARCHIVE] ARCHIVE [URL [VERSION]] > Formula/nosferatab.rb
#
# The archives are what tools/release.sh made on Linux and on a Mac. With only one, the formula is for that system.
# URL is where people get the second, by default from the release of its version on GitHub. VERSION is only for tests,
# which need an older one to upgrade from.
#
# It is a formula and not a cask on purpose. Homebrew marks what a cask downloads, so that macOS asks Apple about it,
# and refuses a program that Apple hasn't checked. It doesn't mark what a formula downloads, but compares its checksum.
set -euo pipefail
linux=
if [ "${1:-}" = --linux ]; then linux=${2:?name the archive}; shift 2; fi
archive=${1:?name the archive}
mac=$archive
case "$archive" in *-linux-x64.tar.gz) linux=$archive mac= ;; esac
version=$(basename "$archive") version=${version#nosferatab-} version=${version%-macos-arm64.tar.gz} version=${version%-linux-x64.tar.gz}
from=https://github.com/Boredphilosopher96/nosferatab/releases/download/v$version
sum() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d ' ' -f 1; }
fill=(-e "s|@VERSION@|${3:-$version}|")
# add BLOCK MARK ARCHIVE END-OF-ITS-NAME: fills the block of one system, or drops it.
add() {
  if [ -z "$3" ]; then fill+=(-e "/^  $1 do\$/,/^\$/d"); return; fi
  local file; file=$(basename "$3")
  [ "$file" = "nosferatab-$version-$4.tar.gz" ] || { echo "formula.sh: $file isn't nosferatab-$version-$4.tar.gz" >&2; exit 1; }
  local url=$from/$file; [ "$3" != "$archive" ] || url=${given:-$url}
  fill+=(-e "s|@$2_URL@|$url|" -e "s|@$2_SHA256@|$(sum "$3")|")
}
given=${2:-}
add on_macos MACOS "$mac" macos-arm64
add on_linux LINUX "$linux" linux-x64
sed "${fill[@]}" "$(dirname "$0")/nosferatab.rb.in"
