#!/usr/bin/env bash
# Builds the program that is shipped:
#
#   tools/build.sh [OUT]     (default: out/nosferatab)
#
# It is one executable: app/main.c around Blood built as a static library, so that a failed check ends
# one page instead of the process. `blood build nosferatab.main` still makes a program for quick tries,
# which ends at the first failed check. Run native/deps/build.sh first.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
export PATH="$HOME/.local/blood:$PATH"

out=${1:-out/nosferatab}
mkdir -p "$(dirname "$out")"
out=$(cd "$(dirname "$out")" && pwd)/$(basename "$out")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Blood makes no static library from packages that name libraries to link, because it can't carry the
# names along. So build a copy without the names, and link here.
{ git ls-files --cached --others --exclude-standard | grep -E '\.blood$|^(app|native)/.*\.[ch]$|\.lock$'; } | tar cf - -T - | tar xf - -C "$work"
libs=() frameworks=()
for p in native/*/package.blood; do
  dir=$(dirname "$p")
  if [ -d "$dir/lib" ]; then libs+=("$PWD/$dir"/lib/*.a); fi
  # shellcheck disable=SC2207
  frameworks+=($(grep -E '^ *macos: Link' "$p" | grep -oE 'frameworks: \[[^]]*\]' | grep -oE '"[^"]+"' | tr -d '"' || true))
  sed -i.bak -E '/^ *(common|macos|linux): Link \{.*(libs|frameworks): \[/d' "$work/$p"
done
(
  cd "$work"
  blood pkg fetch
  blood build app --release --emit staticlib --emit-header nosferatab.h -o libnosferatab.a
) >&2

if [ "$(uname -s)" = Darwin ]; then
  link=(-arch arm64 -mmacosx-version-min=15.0 -Wl,-dead_strip -lc++)
  # shellcheck disable=SC2207
  for f in $(printf '%s\n' "${frameworks[@]}" | sort -u); do link+=(-framework "$f"); done
else
  link=(-Wl,--gc-sections -lfontconfig -lstdc++ -lm -pthread -ldl)
fi
program() { # out, flags of the compiler
  local to=$1
  shift
  clang -O2 -Wall -Wextra -Werror "$@" -I"$work" app/main.c "$work/libnosferatab.a" "${libs[@]}" "${link[@]}" -o "$to"
}
# The first program sets one page's world up and writes it down. The second carries that along, so that
# its pages start from a copy instead (native/v8/nt_v8.h has the details).
program "$work/first"
"$work/first" --write-snapshot "$work/snapshot.bin"
program "$out" "-DNOSFERATAB_SNAPSHOT=\"$work/snapshot.bin\""
echo "built $out" >&2
