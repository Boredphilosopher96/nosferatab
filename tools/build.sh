#!/usr/bin/env bash
# Builds the program that is shipped:
#
#   tools/build.sh [OUT]     (default: out/nosferatab)
#
# It is one executable: program/main.c around Blood built as a static library, so that a failed check ends
# one page instead of the process. `blood build nosferatab.main` still makes a program for quick tries,
# which ends at the first failed check and is a fifth slower. Run native/deps/build.sh first.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
export PATH="${NT_BLOOD:-$HOME/.local/blood}:$PATH"

out=${1:-out/nosferatab}
mkdir -p "$(dirname "$out")"
out=$(cd "$(dirname "$out")" && pwd)/$(basename "$out")
# Always the same folder, because Blood builds again only what changed in a folder it knows, and keeps
# 1.5 GB for each one. A second build at the same time gets a folder of its own.
work=$PWD/out/release
mkdir -p out
if [ -f "$work.lock" ] && ! kill -0 "$(cat "$work.lock")" 2>/dev/null; then rm -f "$work.lock"; fi
if (set -C; echo $$ > "$work.lock") 2>/dev/null; then
  trap 'rm -f "$work.lock"' EXIT
  mkdir -p "$work"
  rm -rf "${work:?}"/*
else
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
fi

# Blood makes no static library from packages that name libraries to link, because it can't carry the
# names along. So build a copy without the names, and link here.
{ git ls-files --cached --others --exclude-standard | grep -E '\.blood$|^(app|program|native)/.*\.[ch]$|\.lock$'; } | tar cf - -T - | tar xf - -C "$work"
libs=() frameworks=() mac_libs=() begin=()
for p in native/*/package.blood; do
  dir=$(dirname "$p")
  if [ -d "$dir/lib" ]; then libs+=("$PWD/$dir"/lib/*.a); fi
  # shellcheck disable=SC2207
  frameworks+=($(grep -E '^ *macos: Link' "$p" | grep -oE 'frameworks: \[[^]]*\]' | grep -oE '"[^"]+"' | tr -d '"' || true))
  # shellcheck disable=SC2207
  mac_libs+=($(grep -E '^ *macos: Link' "$p" | grep -oE '[{,] *libs: \[[^]]*\]' | grep -oE '"[^"]+"' | tr -d '"' || true))
  # A line that also names C sources keeps those.
  sed -i.bak -E -e '/c_sources/s/, lib_dirs: \[[^]]*\], libs: \[[^]]*\]//' -e '/^ *(common|macos|linux): Link \{.*(libs|frameworks): \[/d' "$work/$p"
done
# For tools/crash-test.mjs --in-call: a program in which one attribute's value fails a check, deep in the
# DOM, and so does one type of a Blob with a URL, for workers.
if [ -n "${NT_TEST_TRAP:-}" ]; then
  trap_in() { # FILE START-OF-FUNCTION CHECK
    awk -v check="$3" -v start="$2" '{ print } index($0, start) == 1 && /\{$/ { print "    " check }' "$work/$1" > "$work/$1.new"
    if cmp -s "$work/$1" "$work/$1.new"; then echo "tools/build.sh: found no place for the test's failing check in $1" >&2; exit 1; fi
    mv "$work/$1.new" "$work/$1"
  }
  trap_in engine/dom/doc.blood 'pub fn Doc.set_attr(' 'assert value != "crash in this call"'
  trap_in engine/page/load.blood 'pub fn Page.keep_blob(' 'assert mime != "crash/in-this-call"'
fi
(
  cd "$work"
  blood pkg fetch
  # Without --lto, Blood inlines nothing from one source file into another.
  blood build program --release --lto thin --emit staticlib --emit-header nosferatab.h -o libnosferatab.a
) >&2

if [ "$(uname -s)" = Darwin ]; then
  link=(-arch arm64 -mmacosx-version-min=15.0 -Wl,-dead_strip)
  # shellcheck disable=SC2207
  for f in $(printf '%s\n' "${frameworks[@]}" | sort -u); do link+=(-framework "$f"); done
  # shellcheck disable=SC2207
  for l in $(printf '%s\n' ${mac_libs[@]+"${mac_libs[@]}"} | sort -u); do link+=("-l$l"); done
  # program/entry_mac.c knows how this version of Blood enters a call. Other versions use their own entry.
  inner=$(nm "$work/libnosferatab.a" 2>/dev/null | awk '$2 == "T" && $3 ~ /^_blood\$nosferatab\.program_nosferatab\.on_host_call\$[0-9a-f]+$/ { print $3 }')
  if [[ $(blood --version) == "blood 0.0.23 "* && $inner == _blood* && $inner != *$'\n'* ]]; then
    link+=(-DNT_QUICK_ENTRY program/entry_mac.c "-Wl,-alias,$inner,_nosferatab_on_host_call")
  else
    echo "tools/build.sh: this Blood has no quick entry, so property reads are slower" >&2
  fi
else
  # Against an old glibc, so that it starts on old systems too, and with the C++ library inside. native/libc/newer.c has
  # what this leaves out. The order is the one in which clang itself names these files.
  old=native/libc/lib
  part() { clang -print-file-name="$1"; }
  begin=("$old/Scrt1.o" "$old/crti.o" "$(part crtbeginS.o)")
  link=(-fuse-ld=lld "$old/newer.o" -nostdlib -pie -Wl,--gc-sections,--allow-shlib-undefined -Wl,--start-group "$(part libstdc++.a)" "$(part libgcc.a)" "$(part libgcc_eh.a)"
    "$old"/libm*.so.? "$old"/{libpthread.so.0,libdl.so.2,libc.so.6,libc_nonshared.a} "$old"/ld-linux-*.so.* -Wl,--end-group
    "$(part crtendS.o)" "$old/crtn.o" -Wl,--as-needed)
fi
program() { # out, flags of the compiler
  local to=$1
  shift
  clang -O2 -Wall -Wextra -Werror "$@" -I"$work" ${begin[@]+"${begin[@]}"} program/main.c program/large.c "$work/libnosferatab.a" "${libs[@]}" "${link[@]}" -o "$to"
}
# The first program sets one page's world up and writes it down. The second carries that along, so that
# its pages start from a copy instead (native/v8/nt_v8.h has the details).
program "$work/first"
"$work/first" --write-snapshot "$work/snapshot.bin"
program "$work/second" "-DNOSFERATAB_SNAPSHOT=\"$work/snapshot.bin\""
# The third also has the bytecode of its own scripts, which V8 only takes with the same snapshot.
"$work/second" --write-code "$work/own-code.bin" "$PWD/tools/own-code.html"
program "$out" "-DNOSFERATAB_SNAPSHOT=\"$work/snapshot.bin\"" "-DNOSFERATAB_OWN_CODE=\"$work/own-code.bin\""
echo "built $out" >&2
