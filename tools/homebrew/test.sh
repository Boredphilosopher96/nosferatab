#!/usr/bin/env bash
# Installs a release with Homebrew as a person would, upgrades it, tries it and removes it again. It publishes nothing:
# the tap is a folder on this machine, and the archive comes from the disk.
#
#   tools/homebrew/test.sh ARCHIVE
#
# It is made for GitHub's machines, because it installs into Homebrew's own folder. It refuses a machine that already has
# a nosferatab from Homebrew.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
archive=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
stop() { echo "homebrew/test: $1" >&2; exit 1; }
! brew list --formula nosferatab >/dev/null 2>&1 || stop "there is a nosferatab from Homebrew already"

export HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_ENV_HINTS=1
tap=nosferatab-test/local
work=$(mktemp -d)
clean() {
  brew uninstall --formula "$tap/nosferatab" >/dev/null 2>&1 || true
  brew untap "$tap" >/dev/null 2>&1 || true
  rm -rf "$work"
}
trap clean EXIT
export NOSFERATAB_HOME=$work/home
brew --version
brew tap-new --no-git "$tap" >/dev/null
formula=$(brew --repository "$tap")/Formula/nosferatab.rb

echo "== install"
"$here/formula.sh" "$archive" "file://$archive" 0.0.1 > "$formula"
brew install "$tap/nosferatab"

echo "== upgrade"
"$here/formula.sh" "$archive" "file://$archive" > "$formula"
brew upgrade "$tap/nosferatab"
program=$(brew --prefix)/bin/nosferatab
want=$(sed -n 's/^  version "\(.*\)"$/\1/p' "$formula")
# The version before stays where HOMEBREW_NO_INSTALL_CLEANUP is set, as on GitHub's Macs.
[[ "$(brew list --versions nosferatab) " == *" $want "* ]] || stop "Homebrew has $(brew list --versions nosferatab), not $want"
[ "$(basename "$(cd "$(brew --prefix nosferatab)" && pwd -P)")" = "$want" ] || stop "Homebrew doesn't use $want"
[ "$("$program" --version)" = "nosferatab $want" ] || stop "the archive holds $("$program" --version), not $want"

echo "== the program is the one of the archive, signed, and nothing marks it for Apple's check"
tar -xzf "$archive" -C "$work"
cmp "$work"/nosferatab-*/nosferatab "$program" || stop "Homebrew changed the program"
if [ "$(uname -s)" = Darwin ]; then
  codesign --verify --strict "$program"
  codesign -dv "$program" 2>&1 | grep -E '^CodeDirectory.*runtime' || stop "the hardened runtime is gone"
  ! xattr -p com.apple.quarantine "$program" 2>/dev/null || stop "it is marked as downloaded"
fi

echo "== its own checks"
brew test "$tap/nosferatab"
brew style "$tap"
"$program" doctor
