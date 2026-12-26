#!/usr/bin/env bash
# Shows what the program consists of, on Linux and macOS.
#
# Usage: tools/size.sh [PROGRAM [LINK-MAP]]     (default: out/nosferatab)
#
# With a link map, it also shows how much each library adds, and the parts of V8. Blood takes no flags
# for the linker, so the map needs a compiler that adds them. Save this as an executable file:
#
#   #!/bin/sh
#   case "$*" in *.rsp*) exec clang "$@" -fuse-ld=lld -Wl,-Map=/tmp/map ;; esac      # Linux
#   case "$*" in *.rsp*) exec clang "$@" -Wl,-map,/tmp/map ;; esac                   # macOS
#   exec clang "$@"
#
# and build with BLOOD_CC=/path/to/that/file blood build nosferatab.main -o out/nosferatab
set -euo pipefail
export LC_ALL=C

program=${1:-$(cd "$(dirname "$0")/.." && pwd)/out/nosferatab}
map=${2:-}
[ -f "$program" ] || { echo "tools/size.sh: no program at $program" >&2; exit 2; }
[ -z "$map" ] || [ -f "$map" ] || { echo "tools/size.sh: no link map at $map" >&2; exit 2; }

# Reads "BYTES<tab>NAME" lines and prints a table, largest first.
table() { # title total
  sort -rn | awk -F'\t' -v title="$1" -v total="$2" '
    function row(name, n) { printf "%-42s %8.2f MB %6.1f%%\n", name, n / 1e6, total ? 100 * n / total : 0 }
    BEGIN { print title }
    $1 >= 50000 { row("  " $2, $1); next }
    { small += $1 }
    END { if (small) row("  everything smaller", small) }'
}

bytes=$(($(wc -c < "$program")))
printf '%-42s %8s MB\n' "$(basename "$program")" "$(awk -v n=$bytes 'BEGIN { printf "%.2f", n / 1e6 }')"

# Names a section for people. Sections without bytes in the file are left out.
names='
  function say(n, s) {
    if (s ~ /^(__text|\.text)$/) s = "code (" s ")"
    else if (s ~ /^(__const|\.rodata)$/) s = "constants, with ICU data (" s ")"
    else if (s ~ /eh_frame|unwind_info|gcc_except/) s = "unwind tables (" s ")"
    else if (s == "__cstring") s = "text constants (" s ")"
    else if (s == "__LINKEDIT") s = "symbols, fixups and signature (" s ")"
    else if (s ~ /^(\.symtab|\.strtab|\.debug)/) s = "symbols, not in a release (" s ")"
    print n "\t" s
  }'
case "$(head -c 4 "$program" | od -An -tx1 | tr -d ' \n')" in
  7f454c46)
    # Section headers rather than `size`, because `size` leaves out the symbols.
    readelf -SW "$program" | sed -n 's/^ *\[ *[0-9]*\] *//p' | awk "$names"'
      function hex(s,  i, n) { for (i = 1; i <= length(s); i++) n = n * 16 + index("0123456789abcdef", substr(s, i, 1)) - 1; return n }
      $1 ~ /^\./ && $2 != "NOBITS" { say(hex($5), $1) }' ;;
  cffaedfe)
    size -m "$program" | awk "$names"'
      /^Segment / { sub(/:$/, "", $2); segment = $2; if (segment == "__LINKEDIT") say($3, segment) }
      /^[ \t]*Section / && !/zerofill/ && $2 !~ /^__(bss|common|thread_bss):/ { sub(/:$/, "", $2); say($3, segment == "__TEXT" || $2 !~ /^__const$/ ? $2 : segment "," $2) }' ;;
  *) echo "tools/size.sh: $program is neither an ELF nor a Mach-O program" >&2; exit 2 ;;
esac | table "By section" "$bytes"

[ -n "$map" ] || exit 0

# Prints "BYTES<tab>GROUP<tab>NAME", where GROUP is lib or v8. It reads the maps of ld64, Apple's
# newer linker and lld. C++ names are mangled in the first two.
groups=$(awk '
  function hex(s,  i, n) {
    sub(/^0x/, "", s); s = tolower(s)
    for (i = 1; i <= length(s); i++) n = n * 16 + index("0123456789abcdef", substr(s, i, 1)) - 1
    return n
  }
  function library(path) {
    if (path ~ /libnt_icudata/) return "ICU data"
    if (path ~ /libnt_v8/) return "V8"
    if (path ~ /libnt_sk/) return "Skia"
    if (path ~ /libnt_text/) return "HarfBuzz and ICU for text"
    if (path ~ /libblood_std|k2-objects|\.blood-link/) return "Blood code and our C"
    if (path ~ /<internal>|linker synthesized/) return "made or merged by the linker"
    return "system"
  }
  function part(s) {
    if (s ~ /embedded_blob_(code|data)_$|^_?Builtins_/) return "builtins"
    if (s ~ /6maglev|maglev::/) return "Maglev compiler"
    if (s ~ /8compiler|compiler::/) return "TurboFan compiler"
    if (s ~ /4wasm|wasm::|Wasm/) return "WebAssembly"
    if (s ~ /temporal_rs|temporal_capi|temporal_rs_|icu_calendar|icu_provider|icu_locale|zerovec|zoneinfo64|calendrical|tinystr|diplomat|ixdtf/) return "Temporal"
    if (s ~ /6icu_78|icu_78::|_78$/) return "ICU code"
    if (s ~ /RegExp|regexp/) return "regular expressions"
    if (s ~ /v8_inspector|v8_crdtp/) return "inspector"
    if (s ~ /simdutf/) return "simdutf"
    if (s ~ /9blob_data|::blob_data/) return "snapshot"
    return "the rest"
  }
  function add(n, lib) { total[lib] += n }
  # Apple
  /^# Object files:/ { apple = 1; at = "files"; next }
  /^# Sections:/ { at = "sections"; next }
  /^# Symbols:/ { at = "symbols"; next }
  /^# Dead Stripped/ { exit }
  /^#/ { next }
  at == "files" { i = index($0, "]"); file[substr($0, 1, i)] = library(substr($0, i + 1)); next }
  at == "sections" { if ($4 ~ /^__(bss|common|thread_bss)$/) { from[++z] = hex($1); to[z] = from[z] + hex($2) } next }
  at == "symbols" {
    n = hex($2); if (!n) next
    a = hex($1)
    for (k = 1; k <= z; k++) if (a >= from[k] && a < to[k]) next
    i = index($0, "["); j = index($0, "]")
    lib = file[substr($0, i, j - i + 1)]
    add(n, lib)
    if (lib == "V8") v8[part(substr($0, j + 2))] += n
    next
  }
  # lld: address, load address, size, alignment, then a section of the program, eight columns further
  # one of an input, and eight further a symbol in it.
  /^ *VMA +LMA/ { lld = 1; next }
  !lld { next }
  {
    text = substr($0, 50); name = text; sub(/^ +/, "", name); indent = length(text) - length(name)
    if (indent < 4) { skip = name ~ /^\.(bss|tbss|symtab|strtab|shstrtab|relro_padding|comment|debug)/; next }
    if (skip) next
    if (indent < 12) { lib = library(name); add(hex($3), lib) }
    else if (lib == "V8") v8[part(name)] += hex($3)
  }
  END {
    if (!apple && !lld) exit 1
    for (k in total) print total[k] "\tlib\t" k
    for (k in v8) print v8[k] "\tv8\t" k
  }' "$map") || { echo "tools/size.sh: $map is not a link map of ld or lld" >&2; exit 2; }

echo
printf '%s\n' "$groups" | awk -F'\t' '$2 == "lib" { print $1 "\t" $3 }' | table "By library" "$bytes"
echo
printf '%s\n' "$groups" | awk -F'\t' '$2 == "v8" { print $1 "\t" $3 }' | table "Within V8, by the names of its functions" "$bytes"
