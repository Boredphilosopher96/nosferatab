#!/usr/bin/env bash
# Makes what people download: out/release/nosferatab-VERSION-SYSTEM.tar.gz and its SHA-256.
#
#   tools/release.sh [--built PROGRAM]     (default: builds the program first)
#
# The archive holds one program, which needs nothing beside it, and the licenses, which the program also
# prints with `nosferatab licenses`. It publishes nothing.
#
# On macOS the program is signed "ad hoc", which every program needs to start on Apple silicon but which
# doesn't say who made it. With SIGN_IDENTITY set to a "Developer ID Application" certificate in the
# keychain, it is signed with that and the hardened runtime, as Apple's notarization asks.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
export PATH="$HOME/.local/blood:$PATH"

program=''
if [ "${1:-}" = --built ]; then program=${2:?name the program}; shift 2; fi
[ $# = 0 ] || { echo "usage: tools/release.sh [--built PROGRAM]" >&2; exit 2; }

if [ -z "$program" ]; then
  program=out/nosferatab
  if [ -x tools/build.sh ]; then tools/build.sh "$program"; else blood build nosferatab.main -o "$program"; fi
fi

case "$(uname -sm)" in
  "Darwin arm64") system=macos-arm64 ;;
  "Linux x86_64") system=linux-x64 ;;
  *) echo "tools/release.sh: no release for $(uname -sm)" >&2; exit 1 ;;
esac
version=$("$program" --version | awk '{ print $2 }')
name=nosferatab-$version-$system
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/$name"
cp "$program" "$work/$name/nosferatab"
cp LICENSE "$work/$name/"

if [ $system = macos-arm64 ]; then
  strip -x "$work/$name/nosferatab" 2>/dev/null
  if [ -n "${SIGN_IDENTITY:-}" ]; then
    codesign --force --options runtime --timestamp --entitlements tools/entitlements.plist --sign "$SIGN_IDENTITY" "$work/$name/nosferatab"
  else
    codesign --force --sign - "$work/$name/nosferatab"
  fi
  codesign --verify --strict "$work/$name/nosferatab"
  # Anything outside the system's own folders wouldn't be there on another Mac.
  other=$(otool -L "$work/$name/nosferatab" | tail -n +2 | awk '{ print $1 }' | grep -vE '^/(usr/lib|System/Library)/' || true)
  [ -z "$other" ] || { echo "tools/release.sh: the program needs $other" >&2; exit 1; }
else
  strip "$work/$name/nosferatab"
fi
"$work/$name/nosferatab" licenses > "$work/$name/THIRD-PARTY-LICENSES.txt"

mkdir -p out/release
rm -f out/release/nosferatab-*-$system.tar.gz*
tar -C "$work" -czf "out/release/$name.tar.gz" "$name"
cd out/release
if command -v sha256sum >/dev/null; then sha256sum "$name.tar.gz"; else shasum -a 256 "$name.tar.gz"; fi > "$name.tar.gz.sha256"
echo "$name.tar.gz: $(($(wc -c < "$name.tar.gz") / 1000000)) MB, the program is $(($(wc -c < "$work/$name/nosferatab") / 1000000)) MB"
