#!/usr/bin/env bash
# Packs the program for other machines: out/archive/nosferatab-VERSION-SYSTEM.tar.gz and its SHA-256.
#
#   tools/release.sh [--built PROGRAM]     (default: builds the program first)
#
# The archive holds one program, which needs nothing beside it, the licenses, which the program also prints with
# `nosferatab licenses`, and where its source is, which the LGPL parts ask for. It publishes nothing.
#
# On macOS tools/sign-mac.sh signs it, without a name by default. With SIGN_IDENTITY set to a "Developer ID
# Application" certificate in the Keychain, it is signed with that, as Apple's notarization asks. Nobody has tried
# that yet.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
export PATH="${NT_BLOOD:-$HOME/.local/blood}:$PATH"

program=''
if [ "${1:-}" = --built ]; then program=${2:?name the program}; shift 2; fi
[ $# = 0 ] || { echo "usage: tools/release.sh [--built PROGRAM]" >&2; exit 2; }

if [ -z "$program" ]; then
  program=out/nosferatab
  tools/build.sh "$program"
fi

case "$(uname -sm)" in
  "Darwin arm64") system=macos-arm64 ;;
  "Linux x86_64") system=linux-x64 ;;
  "Linux aarch64") system=linux-arm64 ;;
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
  tools/sign-mac.sh "$work/$name/nosferatab" ${SIGN_IDENTITY:+"$SIGN_IDENTITY"}
  # Anything outside the system's own folders wouldn't be there on another Mac.
  other=$(otool -L "$work/$name/nosferatab" | tail -n +2 | awk '{ print $1 }' | grep -vE '^/(usr/lib|System/Library)/' || true)
  [ -z "$other" ] || { echo "tools/release.sh: the program needs $other" >&2; exit 1; }
else
  strip "$work/$name/nosferatab"
  # glibc 2.31 and nothing else, or it wouldn't start on Ubuntu 22.04, Debian 12 or in a small container.
  other=$(objdump -p "$work/$name/nosferatab" | awk '$1 == "NEEDED" { print $2 }' | grep -vE '^(libc\.so\.6|libm\.so\.6|libmvec\.so\.1|libpthread\.so\.0|libdl\.so\.2|ld-linux-(x86-64\.so\.2|aarch64\.so\.1))$' || true)
  newer=$(objdump -T "$work/$name/nosferatab" | grep -oE 'GLIBC_[0-9.]+' | sort -uV | awk -F'[_.]' '$3 > 31' || true)
  [ -z "$other$newer" ] || { echo "tools/release.sh: the program needs" $other $newer >&2; exit 1; }
fi
"$work/$name/nosferatab" licenses > "$work/$name/THIRD-PARTY-LICENSES.txt"
# The folders of whoever builds it often hold a person's name. What GitHub's machines built before, such as ANGLE, may
# name theirs.
folders=$(LC_ALL=C strings -a "$work/$name/nosferatab" \
  | grep -F -e "$HOME/" -e "$PWD/" -e "$(pwd -P)/" -e "${CARGO_HOME:-$HOME/.cargo}/" -e "$(dirname "$work")/tmp." \
  | grep -v '/runner/work/_temp/' || true)
[ -z "$folders" ] || { printf 'tools/release.sh: the program names folders of this machine:\n%s\n' "$folders" >&2; exit 1; }
home=https://github.com/Boredphilosopher96/nosferatab
cat > "$work/$name/SOURCE.txt" <<END
Nosferatab $version, built from commit $(git rev-parse HEAD)$(git diff --quiet HEAD || echo " with changes").

Parts of this program are under the GNU Library General Public License, version 2 or later, or the GNU Lesser General
Public License, version 2.1 or later. THIRD-PARTY-LICENSES.txt lists them and has both texts. You may change those parts
and build the program again with them.

The whole source, with the scripts that build it, is beside this program's download:
  $home/releases/tag/v$version
and in the repository:
  $home/tree/$(git rev-parse HEAD)

To build it: tools/install.sh
END

mkdir -p out/archive
rm -f out/archive/nosferatab-*-$system.tar.gz*
# Without the account of whoever packs it.
if tar --version | grep -q GNU; then nobody=(--owner=root:0 --group=root:0); else nobody=(--uid 0 --gid 0 --uname root --gname root); fi
# Nor with macOS's notes on each file, which other systems unpack as files of their own.
export COPYFILE_DISABLE=1
tar -C "$work" "${nobody[@]}" -czf "out/archive/$name.tar.gz" "$name"
owners=$(tar -tvzf "out/archive/$name.tar.gz" | grep -vE ' root[/ ] *root ' || true)
[ -z "$owners" ] || { printf 'tools/release.sh: the archive names its owner:\n%s\n' "$owners" >&2; exit 1; }
cd out/archive
if command -v sha256sum >/dev/null; then sha256sum "$name.tar.gz"; else shasum -a 256 "$name.tar.gz"; fi > "$name.tar.gz.sha256"
echo "$name.tar.gz: $(($(wc -c < "$name.tar.gz") / 1000000)) MB, the program is $(($(wc -c < "$work/$name/nosferatab") / 1000000)) MB"
