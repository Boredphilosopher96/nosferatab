#!/usr/bin/env bash
# Installs nosferatab for the current user, and checks that it works.
#
#   tools/install.sh [--from-ci | --archive FILE] [--to DIR]
#
# Without options it builds the program from this checkout, which takes some ten minutes the first time. It takes
# the version of Blood that this checkout needs if one is in $BLOOD_HOME, ~/.blood, ~/.blood/bin or your PATH, and
# else puts one into $BLOOD_HOME, or ~/.local/blood.
# --from-ci     takes the newest one that GitHub built from main, if someone started such a build in the last
#               30 days. Needs `gh`, signed in.
# --archive     takes an archive that tools/release.sh made, and checks its .sha256 file.
# --to          the folder for the program, ~/.local/bin by default.
#
# It says where it writes before it does. It changes no shell settings, no system folders and no security
# setting of macOS.
set -euo pipefail
stop() { echo "install: $1" >&2; [ -z "${2:-}" ] || echo "         $2" >&2; exit 1; }

here=$(cd "$(dirname "$0")/.." && pwd)
from=build archive='' to=$HOME/.local/bin repo=Boredphilosopher96/nosferatab
while [ $# -gt 0 ]; do
  case "$1" in
    --from-ci) from=ci; shift ;;
    --archive) from=archive archive=${2:?--archive needs a file}; shift 2 ;;
    --to) to=${2:?--to needs a folder}; shift 2 ;;
    -h|--help) sed -n '2,/^set /s/^# \{0,1\}//p' "$0"; exit 0 ;;
    *) stop "unknown option $1" "tools/install.sh --help lists them" ;;
  esac
done

case "$(uname -sm)" in
  "Darwin arm64")
    [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 15 ] || stop "macOS $(sw_vers -productVersion) is too old" "update macOS" ;;
  "Darwin x86_64")
    [ "$(sysctl -n sysctl.proc_translated 2>/dev/null)" != 1 ] || stop "this terminal runs under Rosetta" "open one that doesn't, or run: arch -arm64 $0"
    stop "there is no build for this system yet" "see https://github.com/Boredphilosopher96/nosferatab#install" ;;
  "Linux x86_64" | "Linux aarch64") [ $from != ci ] || stop "--from-ci has no build for this system" "take the archive of a release" ;;
  *) stop "there is no build for this system yet" "see https://github.com/Boredphilosopher96/nosferatab#install" ;;
esac

case "$to" in /*) ;; *) to=$PWD/$to ;; esac
case "$archive" in ''|/*) ;; *) archive=$PWD/$archive ;; esac
echo "install: the program goes to $to/nosferatab"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if [ $from = build ]; then
  if [ "$(uname -s)" = Darwin ]; then
    xcode-select -p >/dev/null 2>&1 || stop "Apple's compiler is missing" "run: xcode-select --install"
  fi
  command -v clang++ >/dev/null || stop "clang++ is missing" "install Clang"
  command -v cargo >/dev/null || stop "Rust's cargo is missing, which a part of V8 needs" "install it from https://rustup.rs, or use --from-ci"
  cd "$here"
  version=$(sed -n 's/^ver=//p' tools/install-blood.sh)
  blood=
  for b in "${BLOOD_HOME:+$BLOOD_HOME/blood}" "$HOME/.blood/blood" "$HOME/.blood/bin/blood" "$HOME/.local/blood/blood" "$(command -v blood || true)"; do
    if [ -n "$b" ] && [ -x "$b" ] && [[ $("$b" --version 2>/dev/null) == "blood $version "* ]]; then blood=$b; break; fi
  done
  if [ -n "$blood" ]; then
    echo "install: takes Blood $version from $(dirname "$blood")"
  else
    blood=${BLOOD_HOME:-$HOME/.local/blood}/blood
    echo "install: puts Blood $version, the compiler, into $(dirname "$blood")"
    tools/install-blood.sh
  fi
  # tools/build.sh takes it from here as well.
  NT_BLOOD=$(cd "$(dirname "$blood")" && pwd)
  export NT_BLOOD PATH="$NT_BLOOD:$PATH"
  echo "install: downloads libraries into ${NT_DEPS_CACHE:-$here/native/deps/cache} and builds in $here/out"
  native/deps/build.sh
  blood pkg fetch
  tools/release.sh
  archive=$(ls "$here"/out/archive/nosferatab-*.tar.gz)
elif [ $from = ci ]; then
  command -v gh >/dev/null || stop "gh, GitHub's command line program, is missing" "install it from https://cli.github.com, or build with tools/install.sh"
  # Only what this repository's own main built, never a pull request's.
  run=$(gh api "repos/$repo/actions/artifacts?name=nosferatab-macos-arm64&per_page=100" --jq \
    '[.artifacts[] | select(.expired | not) | .workflow_run | select(.head_branch == "main" and .head_repository_id == .repository_id)][0].id // empty') \
    || stop "GitHub didn't answer gh" "run: gh auth login"
  [ -n "$run" ] || stop "GitHub has no build from main at the moment" "build it here: tools/install.sh"
  gh run download "$run" --repo "$repo" --name nosferatab-macos-arm64 --dir "$work/ci" || stop "the download failed" "try again, or build it here: tools/install.sh"
  archive=$(ls "$work"/ci/*.tar.gz)
fi

[ -f "$archive" ] || stop "there is no file $archive"
if [ -f "$archive.sha256" ]; then
  want=$(cut -d' ' -f1 "$archive.sha256")
  if command -v sha256sum >/dev/null; then got=$(sha256sum "$archive"); else got=$(shasum -a 256 "$archive"); fi
  [ "${got%% *}" = "$want" ] || stop "$archive is damaged: its checksum is wrong"
else
  echo "install: there is no $archive.sha256, so the archive isn't checked" >&2
fi
mkdir "$work/new"
tar -xzf "$archive" -C "$work/new"
mkdir -p "$to"
# A new file under the old name, so that a running nosferatab keeps its own.
cp "$work"/new/*/nosferatab "$to/.nosferatab.new"
mv -f "$to/.nosferatab.new" "$to/nosferatab"
to=$(cd "$to" && pwd)

echo "installed $("$to/nosferatab" --version) in $to"
if [ "$(uname -s)" = Darwin ]; then profile="~/.zshrc"; else profile="~/.profile"; fi
case ":$PATH:" in
  *":$to:"*) ;;
  *) echo "$to is not in your PATH. Add this line to $profile, and open a new terminal:"
     echo "  export PATH=\"$to:\$PATH\"" ;;
esac
echo
"$to/nosferatab" doctor
