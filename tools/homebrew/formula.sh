#!/usr/bin/env bash
# Prints the Homebrew formula of a release.
#
#   tools/homebrew/formula.sh --linux LINUX-ARCHIVE LINUX-ARM-ARCHIVE MAC-ARCHIVE > Formula/nosferatab.rb
#   tools/homebrew/formula.sh ARCHIVE URL [VERSION]          for tests on the system of ARCHIVE
#
# The archives are what tools/release.sh made on each system. People get them from the release on GitHub, tests from URL.
# Tests also need an older VERSION to upgrade from.
#
# It is a formula and not a cask on purpose. Homebrew marks what a cask downloads, so that macOS asks Apple about it,
# and refuses a program that Apple hasn't checked. It doesn't mark what a formula downloads, but compares its checksum.
set -euo pipefail
linux=
if [ "${1:-}" = --linux ]; then linux=${2:?name the archive} arm=${3:?name the archive for ARM}; shift 3; fi
archive=${1:?name the archive}
version=$(basename "$archive") version=${version#nosferatab-} version=${version%-macos-arm64.tar.gz} version=${version%-linux-*.tar.gz}
sum() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d ' ' -f 1; }
address() { # archive, end of its name
  local file; file=$(basename "$1")
  [ "$file" = "nosferatab-$version-$2.tar.gz" ] || { echo "formula.sh: $file isn't nosferatab-$version-$2.tar.gz" >&2; exit 1; }
  echo "https://github.com/Boredphilosopher96/nosferatab/releases/download/v$version/$file"
}
if [ -n "$linux" ]; then
  mac_url=$(address "$archive" macos-arm64) linux_url=$(address "$linux" linux-x64) arm_url=$(address "$arm" linux-arm64)
else
  mac_url=${2:?name the address for the test} linux_url=$2 linux=$archive arm_url=$2 arm=$archive
fi
sed -e "s|@VERSION@|${3:-$version}|" -e "s|@MACOS_URL@|$mac_url|" -e "s|@MACOS_SHA256@|$(sum "$archive")|" \
  -e "s|@LINUX_URL@|$linux_url|" -e "s|@LINUX_SHA256@|$(sum "$linux")|" \
  -e "s|@LINUX_ARM_URL@|$arm_url|" -e "s|@LINUX_ARM_SHA256@|$(sum "$arm")|" "$(dirname "$0")/nosferatab.rb.in"
