#!/usr/bin/env bash
# Builds the release on a Mac and tries it as the workflow "release build" does: the examples, the crash test, then
# install, upgrade and removal with a Homebrew of its own. It publishes nothing and leaves the Mac's own Homebrew alone.
#
#   BREW_TRIAL=FOLDER tools/homebrew/try-release.sh COMMIT
#
# FOLDER gets that Homebrew. It must not be a temporary one: Homebrew's sandbox leaves those open, and refuses to run
# from one. Everything else goes into one temporary folder, which stays, since the archive is in it.
set -euo pipefail
commit=${1:?name the full commit}
brew=${BREW_TRIAL:?name a folder for a Homebrew of its own}
work=$(cd "$(mktemp -d)" && pwd -P)
echo "folder: $work"
export NOSFERATAB_HOME=$work/home
unset NODE_USE_SYSTEM_CA SIGN_IDENTITY
git clone -q https://github.com/Boredphilosopher96/nosferatab "$work/nosferatab"
cd "$work/nosferatab"
git checkout -q "$commit"
tools/install.sh --to "$work/bin"
archive=$(ls "$PWD"/out/archive/nosferatab-*-macos-arm64.tar.gz)
for i in 1 2 3 4 5; do echo "== $i"; node examples/check.mjs --browser "$work/bin/nosferatab"; done
node tools/crash-test.mjs "$work/bin/nosferatab"
[ -x "$brew/bin/brew" ] || git clone -q --depth 1 https://github.com/Homebrew/brew "$brew"
mkdir "$work/person" "$work/brew-tmp"
env -i HOME="$work/person" USER="$(id -un)" LANG=en_US.UTF-8 TMPDIR="$work/brew-tmp" PATH="$brew/bin:/usr/bin:/bin:/usr/sbin:/sbin" \
  HOMEBREW_CACHE="$work/brew-cache" HOMEBREW_LOGS="$work/brew-logs" HOMEBREW_TEMP="$work/brew-tmp" HOMEBREW_NO_ANALYTICS=1 \
  bash tools/homebrew/test.sh "$archive"
echo "all is well: $archive"
