#!/usr/bin/env python3
"""Writes engine/text/punctuation.blood: the characters that Unicode counts as punctuation, for
::first-letter. Run from the repository root, after `pip install unicodedata2==17.0.0`, which has the
Unicode version of ICU 78, as Chromium 161 does."""
import pathlib, sys
import unicodedata2 as u

assert u.unidata_version == "17.0.0", u.unidata_version
OPEN, DASH, OTHER = 0, 1, 2
CLASS = {"Ps": OPEN, "Pd": DASH, "Pc": OTHER, "Pe": OTHER, "Pi": OTHER, "Pf": OTHER, "Po": OTHER}
runs = []
for c in range(0x110000):
    k = CLASS.get(u.category(chr(c)))
    if k is None: continue
    if runs and runs[-1][1] == c - 1 and runs[-1][2] == k: runs[-1][1] = c
    else: runs.append([c, c, k])

# First character, how many more follow, and the class, in one number.
words = [f"0x{(a << 10 | (b - a) << 2 | k):x}" for a, b, k in runs]
assert all(b - a < 256 for a, b, _ in runs)
lines = [", ".join(words[i:i + 12]) for i in range(0, len(words), 12)]
OUT = pathlib.Path("engine/text/punctuation.blood")
OUT.write_text(f'''/// Which characters Unicode 17 counts as punctuation. Written by tools/gen-punctuation.py; do not edit
/// the table.
namespace nt.text.unicode

@derive(Copy, Eq, Show)
pub enum Punctuation {{ None, Open, Dash, Other }}

/// Runs of characters: the first one, how many more follow (8 bits), and the class (2 bits).
priv const PUNCTUATION: [u32; {len(words)}] = [
    {(chr(10) + "    ").join(lines)}
]

pub fn punctuation(c: u32) -> Punctuation {{
    let lo: u64 = 0
    let hi = PUNCTUATION.len()
    while lo < hi {{
        let middle = (lo + hi) / 2
        if PUNCTUATION[middle] >> 10 <= c {{ lo = middle + 1 }} else {{ hi = middle }}
    }}
    if lo == 0 {{ return .None }}
    let run = PUNCTUATION[lo - 1]
    if c - (run >> 10) > (run >> 2) & 255 {{ return .None }}
    match run & 3 {{ {OPEN} => .Open, {DASH} => .Dash, _ => .Other }}
}}
''')
print(len(runs), "runs")
