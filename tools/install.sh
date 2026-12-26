#!/usr/bin/env bash
# Installs nosferatab for the current user, and checks that it works.
#
#   tools/install.sh [--from-ci | --archive FILE] [--to DIR]
#
# Without options it builds the program from this checkout, which takes a few minutes the first time.
# --from-ci     takes the newest one that GitHub built from main. Needs `gh`, signed in.
# --archive     takes an archive that tools/release.sh made, and checks its .sha256 file.
# --to          the folder for the program, ~/.local/bin by default.
#
# It changes nothing else: no shell settings, no system folders, and no macOS security setting.
set -euo pipefail
stop() { echo "install: $1" >&2; [ -z "${2:-}" ] || echo "         $2" >&2; exit 1; }

here=$(cd "$(dirname "$0")/.." && pwd)
from=build archive='' to=$HOME/.local/bin repo=Boredphilosopher96/nosferatab
while [ $# -gt 0 ]; do
  case "$1" in
    --from-ci) from=ci; shift ;;
    --archive) from=archive archive=${2:?--archive needs a file}; shift 2 ;;
    --to) to=${2:?--to needs a folder}; shift 2 ;;
    -h|--help) sed -n '2,12s/^# \{0,1\}//p' "$0"; exit 0 ;;
    *) stop "unknown option $1" "tools/install.sh --help lists them" ;;
  esac
done

case "$(uname -sm)" in
  "Darwin arm64")
    [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 15 ] || stop "this Mac has macOS $(sw_vers -productVersion), and nosferatab needs 15 or later" ;;
  "Darwin x86_64")
    [ "$(sysctl -n sysctl.proc_translated 2>/dev/null)" != 1 ] || stop "this terminal runs under Rosetta" "open one that doesn't, or run: arch -arm64 $0"
    stop "this Mac has an Intel chip, and nosferatab needs an M chip" ;;
  "Linux x86_64") echo "install: on Linux nosferatab is for development only" >&2 ;;
  *) stop "nosferatab doesn't run on $(uname -sm)" ;;
esac

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if [ $from = build ]; then
  if [ "$(uname -s)" = Darwin ]; then
    xcode-select -p >/dev/null 2>&1 || stop "Apple's compiler is missing" "run: xcode-select --install"
  fi
  command -v clang++ >/dev/null || stop "clang++ is missing" "install Clang"
  command -v cargo >/dev/null || stop "Rust's cargo is missing, which a part of V8 needs" "install it from https://rustup.rs, or use --from-ci"
  cd "$here"
  tools/install-blood.sh
  export PATH="$HOME/.local/blood:$PATH"
  native/deps/build.sh
  blood pkg fetch
  tools/release.sh
  archive=$(ls out/release/nosferatab-*.tar.gz)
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
case ":$PATH:" in
  *":$to:"*) ;;
  *) echo "$to is not in your PATH. Add this line to ~/.zshrc, and open a new terminal:"
     echo "  export PATH=\"$to:\$PATH\"" ;;
esac
echo
"$to/nosferatab" doctor
