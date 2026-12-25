#!/usr/bin/env python3
"""Writes engine/layout/lists/counter_table.blood from Blink's core/css/ua_counter_style_map.cc.

Usage: tools/gen-counter-styles.py ua_counter_style_map.cc
"""
import pathlib, re, sys

OUT = pathlib.Path("engine/layout/lists/counter_table.blood")
KEYS = {"kDecimal": "decimal", "kLowerAlpha": "lower-alpha", "kUpperAlpha": "upper-alpha", "kLowerRoman": "lower-roman",
        "kUpperRoman": "upper-roman", "kDisc": "disc", "kCircle": "circle", "kSquare": "square",
        "kDisclosureOpen": "disclosure-open", "kDisclosureClosed": "disclosure-closed"}
BASE = {"system": "symbolic", "symbols": [], "negative": "-", "pad": 0, "range": None, "prefix": "", "suffix": ". ", "fallback": "decimal"}


def text(token):
    """A CSS string or identifier without its quotes and escapes."""
    if token[0] in "'\"":
        token = token[1:-1]
    return re.sub(r"\\([0-9A-Fa-f]{1,6})\s?|\\(.)", lambda m: chr(int(m[1], 16)) if m[1] else m[2], token)


def tokens(value):
    return re.findall(r"\"[^\"]*\"|'[^']*'|(?:\\[0-9A-Fa-f]{1,6}\s?|[^\s,])+|,", value)


def quote(s):
    return '"' + "".join(c if c.isprintable() and c not in '"\\$' else "\\u{%x}" % ord(c) for c in s) + '"'


source = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
styles = {}
for key, name, body in re.findall(r'ua_rules\.Set\((?:keywords::(\w+)|AtomicString\("([\w-]+)"\)), R"CSS\((.*?)\)CSS"\)', source, re.S):
    row = {}
    for prop, value in re.findall(r"([\w-]+):((?:\"[^\"]*\"|'[^']*'|[^;])*);", body):
        words = tokens(value)
        if prop == "system":
            row["system"] = words[0]
            if words[0] == "extends":
                row["extends"] = words[1]
        elif prop == "symbols":
            row["symbols"] = [text(w) for w in words]
        elif prop == "additive-symbols":
            row["symbols"] = [text(w) for w in words if w != ","]
        elif prop == "pad":
            assert text(words[1]) == "0"
            row["pad"] = int(words[0])
        elif prop == "range":
            assert len(words) == 2, words
            row["range"] = tuple({"infinite": 2**31 - 1}.get(w) or int(w) for w in words)
        elif prop in ("negative", "prefix", "suffix"):
            assert len(words) == 1, words
            row[prop] = text(words[0])
        elif prop == "fallback":
            row["fallback"] = words[0]
        else:
            raise SystemExit(f"unknown descriptor {prop}")
    styles[name or KEYS[key]] = row


def resolved(name):
    row = styles[name]
    if "extends" not in row:
        return {**BASE, **row}
    return {**resolved(row["extends"]), **{k: v for k, v in row.items() if k not in ("system", "extends")}}


lines = []
for name in sorted(styles):
    r = resolved(name)
    assert not any(" " in s or not s for s in r["symbols"]), name
    system = "".join(p.capitalize() for p in r["system"].replace("-internal-", "").split("-"))
    span = f".Some(({r['range'][0]}, {r['range'][1]}))" if r["range"] else ".None"
    lines.append(f"    CounterStyle {{ name: {quote(name)}, system: .{system}, symbols: {quote(' '.join(r['symbols']))}\n"
                 f"        range: {span}, pad: {r['pad']}, negative: {quote(r['negative'])}, prefix: {quote(r['prefix'])}"
                 f", suffix: {quote(r['suffix'])}, fallback: {quote(r['fallback'])} }}\n")
OUT.write_text("/// Written by tools/gen-counter-styles.py from Blink's core/css/ua_counter_style_map.cc.\nnamespace nt.layout\n\n"
               f"/// Sorted by name.\npriv const COUNTER_STYLES: [CounterStyle; {len(lines)}] = [\n{''.join(lines)}]\n", encoding="utf-8")
