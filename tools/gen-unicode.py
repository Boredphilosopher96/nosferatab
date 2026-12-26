#!/usr/bin/env python3
"""Writes engine/text/unicode_data.blood: the character properties that Blink asks ICU for while it
splits and breaks text. Run from the repository root:

    tools/gen-unicode.py <directory with libicuuc.so.78>

ICU 78 has Unicode 17, as Chromium 161 does. Emoji properties come from Blink's own, newer list."""
import ctypes, glob, pathlib, re, sys, urllib.request

EMOJI_URL = ("https://raw.githubusercontent.com/chromium/chromium/161.0.8219.4/"
             "third_party/blink/renderer/platform/text/character_emoji_data.h")
lib_dir = pathlib.Path(sys.argv[1]).resolve()
ctypes.CDLL(glob.glob(str(lib_dir / "libicudata.*78"))[0], mode=ctypes.RTLD_GLOBAL)
icu = ctypes.CDLL(glob.glob(str(lib_dir / "libicuuc.*78"))[0])
VER = "_78"
fn = lambda name: getattr(icu, name + VER)
err = ctypes.c_int(0)

# UProperty and UScriptCode values from unicode/uchar.h and unicode/uscript.h.
GCB, LB, EAW, BRACKET, INCB = 0x1012, 0x1008, 0x1004, 0x1015, 0x101A
DEFAULT_IGNORABLE, IDEOGRAPHIC, EXT_PICT = 5, 17, 64
SOFT_DOTTED, CASED, CASE_IGNORABLE = 27, 49, 50
COMMON, INHERITED, BOPOMOFO, HAN, HIRAGANA, KATAKANA, LATIN, KANA_HIRA, UNKNOWN = 0, 1, 5, 17, 20, 22, 25, 54, 103
fn("uscript_getShortName").restype = ctypes.c_char_p
for name in ("u_charType", "u_hasBinaryProperty", "uscript_hasScript", "ubrk_isBoundary"): fn(name).restype = ctypes.c_int8
fn("u_getCombiningClass").restype = ctypes.c_uint8

def prop(c, p): return fn("u_getIntPropertyValue")(c, p)
def binary(c, p): return bool(fn("u_hasBinaryProperty")(c, p))
def script_of(c): return fn("uscript_getScript")(c, ctypes.byref(err))

def extensions(c):
    buf = (ctypes.c_int * 64)()
    e = ctypes.c_int(0)
    n = fn("uscript_getScriptExtensions")(c, buf, 64, ctypes.byref(e))
    assert e.value <= 0 and n <= 32
    return list(buf[:n])

def scripts(c):
    """IcuScriptData::GetScripts in script_run_iterator.cc."""
    primary = script_of(c)
    if primary in (KATAKANA, KANA_HIRA): primary = HIRAGANA
    if primary == HIRAGANA: return (HIRAGANA,)
    d = extensions(c)
    count = len(d)
    if primary == d[0]: return tuple(d)
    if primary not in (INHERITED, COMMON):
        if primary in d[1:]:
            i = d.index(primary, 1)
            d[0], d[i] = d[i], d[0]
        else:
            d.append(primary)
            d[0], d[-1] = d[-1], d[0]
        return tuple(d)
    if primary == COMMON:
        if count == 1: return (COMMON, d[0])
        for i in range(1, len(d)):
            if d[0] == LATIN or d[i] < d[0]: d[0], d[i] = d[i], d[0]
        return tuple(d)
    d.append(d[0])
    d[0] = primary
    for i in range(2, len(d)):
        if d[1] == LATIN or d[i] < d[1]: d[1], d[i] = d[i], d[1]
    return tuple(d)

LIKELY_BLOCKS = [(0x3000, 0x303F), (0x3040, 0x30FF), (0x0600, 0x06FF), (0x0750, 0x077F), (0x08A0, 0x08FF),
                 (0x0870, 0x089F), (0x10EC0, 0x10EFF), (0xFB50, 0xFDFF), (0xFE70, 0xFEFF), (0x0E00, 0x0E7F),
                 (0x0370, 0x03FF), (0x0900, 0x097F), (0x0530, 0x058F), (0x10A0, 0x10FF), (0x0C80, 0x0CFF),
                 (0x10330, 0x1034F)]

def likely_script(c):
    """HasLikelyScript in character.cc."""
    s = script_of(c)
    if s in (COMMON, INHERITED): return any(a <= c <= b for a, b in LIKELY_BLOCKS)
    return s != UNKNOWN

src = urllib.request.urlopen(EMOJI_URL).read().decode()
def emoji_set(name):
    out = set()
    for kind in ("Array", "Ranges"):
        m = re.search(r"\bk" + name + kind + r"\b[^{]*\{(.*?)\}\);", src, re.S)
        v = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", m.group(1))]
        if kind == "Array": out.update(v)
        else:
            for a, b in zip(v[::2], v[1::2]): out.update(range(a, b + 1))
    return out
EMOJI, EMOJI_PRES, EMOJI_BASE = (emoji_set(n) for n in ("IsEmoji", "IsEmojiPresentation", "IsEmojiModifierBase"))

def emoji_category(c):
    """GetEmojiSegmentationCategory. 16 is any other character."""
    if c <= 0x7F: return 7 if chr(c) in "0123456789#*" else 16
    single = {0x20E3: 8, 0x20E0: 9, 0x200D: 10, 0xFE0E: 11, 0xFE0F: 12, 0x1F3F4: 13, 0xE007F: 15}
    if c in single: return single[c]
    if 0xE0030 <= c <= 0xE0039 or 0xE0061 <= c <= 0xE007A: return 14
    if c in EMOJI_BASE: return 3
    if 0x1F3FB <= c <= 0x1F3FF: return 4
    if 0x1F1E6 <= c <= 0x1F1FF: return 6
    if c in EMOJI_PRES: return 2
    if c in EMOJI: return 1
    if binary(c, EXT_PICT) and fn("u_charType")(c) == 0: return 0  # reserved for future emoji
    return 16

START, END, OTHER_PUNCTUATION = 20, 21, 23
def has_script(c, wanted): return any(fn("uscript_hasScript")(c, s) for s in wanted)

def han_kerning(c):
    """HanKerningCharType, from SetHanKerning in character_property_data_generator.cc."""
    single = {0x2018: 9, 0x201C: 9, 0x2019: 10, 0x201D: 10, 0x3000: 3, 0x3001: 6, 0x3002: 6, 0xFF0C: 6, 0xFF0E: 6,
              0xFF1A: 7, 0xFF1B: 8, 0xB7: 3, 0x2027: 3, 0x30FB: 3}
    if c in single: return single[c]
    gc = fn("u_charType")(c)
    if gc not in (START, END): return 0
    wide = 0x3000 <= c <= 0x303F or prop(c, EAW) == 3
    return (1 if wide else 4) + (gc == END)

# Bopomofo, Han, Hangul, Hiragana, Katakana, Khitan small script, Nushu, Tangut and Yi.
CJK_SCRIPTS = (5, 17, 18, 20, 22, 191, 150, 154, 41)
def east_asian_spacing(c):
    """EastAsianSpacingType, from SetEastAsianSpacing in the same file: 0 other, 1 narrow, 2 conditional, 3 wide."""
    gc, width = fn("u_charType")(c), prop(c, EAW)
    if gc == 0: return 0
    if c == 0x3013: return 3
    cjk = script_of(c) in CJK_SCRIPTS or width not in (0, 4) and has_script(c, CJK_SCRIPTS)
    if cjk and width != 2 and gc not in (11, 19, 20, 21, 22, 23, 24, 25, 27, 28, 29): return 3
    if gc == OTHER_PUNCTUATION and width not in (2, 3, 5):
        return 0 if c in (0x22, 0x27, 0x2A, 0x2F, 0xB7, 0x2020, 0x2021, 0x2026) else 2
    return 1 if 1 <= gc <= 9 and width not in (2, 3, 5) else 0

sets, records = {}, {}
def record(c):
    s = sets.setdefault(scripts(c), len(sets))
    gc = fn("u_charType")(c)
    lb = prop(c, LB)
    r = s                                      # bits 0-9
    r |= lb << 10                              # 10-15
    r |= prop(c, GCB) << 16                    # 16-20
    r |= emoji_category(c) << 21               # 21-25
    r |= prop(c, BRACKET) << 26                # 26-27
    r |= prop(c, INCB) << 28                   # 28-29
    r |= binary(c, EXT_PICT) << 30
    r |= (prop(c, EAW) in (2, 3, 5)) << 31     # Halfwidth, Fullwidth, Wide
    r |= (1 <= gc <= 5 or 9 <= gc <= 11) << 32 # letter or number
    r |= (6 <= gc <= 8) << 33                  # mark
    r |= binary(c, DEFAULT_IGNORABLE) << 34
    r |= (gc == 17) << 35                      # private use
    r |= likely_script(c) << 36
    r |= (0xD800 <= c <= 0xDFFF) << 37
    r |= (script_of(c) in (COMMON, INHERITED)) << 38
    r |= binary(c, CASED) << 39
    r |= binary(c, CASE_IGNORABLE) << 40
    r |= binary(c, SOFT_DOTTED) << 41
    ccc = fn("u_getCombiningClass")(c)
    r |= (2 if ccc == 230 else 1 if ccc else 0) << 42 # combining class: 1 not above, 2 above
    r |= han_kerning(c) << 44                  # 44-47
    r |= east_asian_spacing(c) << 48           # 48-49
    return records.setdefault(r, len(records))

starts, values, pages = [], [], []
last = -1
for c in range(0x110000):
    if c % 256 == 0: pages.append(len(starts))
    v = record(c)
    if v != last or (c % 256 == 0 and c < 0x20000):
        # Every page below 0x20000 starts a run, so a lookup never looks outside its page.
        starts.append(c); values.append(v); last = v
top = pages[0x200]
pages = pages[:0x201]
assert len(sets) < 1024 and len(records) < 65536 and len(starts) < 65536

flat, offs = [], [0]
for s in sets:
    flat += s; offs.append(len(flat))
assert max(flat) < 256
used = sorted(set(flat))
tags = [0] * 256
for s in used:
    t = {COMMON: b"Zyyy", INHERITED: b"Zinh"}.get(s) or fn("uscript_getShortName")(s)
    tags[s] = int.from_bytes(t, "big")

brackets = [(c, fn("u_getBidiPairedBracket")(c)) for c in range(0x110000) if prop(c, BRACKET) == 2]

# The pair table of LineBreakData in character_property_data_generator.cc.
fn("ubrk_open").restype = ctypes.c_void_p
def pair_table():
    lo, hi = 0x21, 0xFF
    t = [[0] * 256 for _ in range(256)]
    for a in range(lo, hi + 1):
        for b in range(lo, hi + 1):
            e = ctypes.c_int(0)
            text = (ctypes.c_uint16 * 3)(a, b, 0)
            it = fn("ubrk_open")(2, b"en", text, 2, ctypes.byref(e))
            assert e.value <= 0 and it
            t[a][b] = int(bool(fn("ubrk_isBoundary")(ctypes.c_void_p(it), 1)))
            fn("ubrk_close")(ctypes.c_void_p(it))
    def put(a0, a1, b0, b1, v):
        for a in range(a0, a1 + 1):
            for b in range(b0, b1 + 1): t[a][b] = int(v)
    o = lambda ch: ord(ch) if isinstance(ch, str) else ch
    A = ("!", 0x7F)
    rules = [(*A, *A, 0)]
    rules += [(*A, c, c, 1) for c in "(<[{"]
    rules += [("-", "-", *A, 1), ("?", "?", *A, 1), ("-", "-", "$", "$", 0), (*A, "!", "!", 0),
              ("?", "?", '"', '"', 0), ("?", "?", "'", "'", 0)]
    rules += [(*A, c, c, 0) for c in "),./"]
    rules += [("-", "-", "0", "9", 0)]
    rules += [(*A, c, c, 0) for c in ":;?]}"]
    rules += [(a, b, *A, 0) for a, b in ["$$", "''", "((", "//", "09", "<<", "@@", "AZ", "[[", "^`", "az", "{{"]]
    rules += [(0x7F, 0x7F, *A, 0)]
    for a0, a1, b0, b1, v in rules: put(o(a0), o(a1), o(b0), o(b1), v)
    return t
pairs = []
for row in pair_table():
    for w in range(4): pairs.append(sum(row[w * 64 + i] << i for i in range(64)))

out = ["/// Character properties, generated by tools/gen-unicode.py from ICU 78 and Blink's emoji list.",
       "/// Do not edit.", "namespace nt.text.unicode_data", ""]
def table(doc, name, ty, v, fmt=str):
    out.append("/// " + doc)
    out.append(f"pub const {name}: [{ty}; {len(v)}] = [")
    line = "   "
    for x in v:
        s = " " + fmt(x) + ","
        if len(line) + len(s) > 118: out.append(line); line = "   "
        line += s
    out.extend([line, "]", ""])
table("First run of each 256-character page below U+20000, and the first run after them.", "PAGES", "u16", pages)
table("First character of each run of equal properties.", "RUN_STARTS", "u32", starts)
table("Row in `RECORDS` for each run.", "RUN_RECORDS", "u16", values)
table("Distinct combinations of properties. The fields are read in unicode.blood.", "RECORDS", "u64", list(records), hex)
table("Where each script list starts in `SCRIPTS`.", "SCRIPT_LISTS", "u16", offs)
table("Script lists as ICU script codes, ordered as ScriptRunIterator orders them.", "SCRIPTS", "u8", flat)
table("ISO 15924 tag of each ICU script code in use.", "SCRIPT_TAGS", "u32", tags, hex)
table("Closing brackets, ascending.", "CLOSERS", "u32", [a for a, _ in brackets], hex)
table("The opening bracket of each.", "OPENERS", "u32", [b for _, b in brackets], hex)
table("Bit `next` of row `last`: a line may break between two Latin-1 characters.", "BREAK_PAIRS", "u64", pairs, hex)
pathlib.Path("engine/text/unicode_data.blood").write_text("\n".join(out).rstrip() + "\n")
print(f"{len(starts)} runs, {top} below U+20000, {len(records)} records, {len(sets)} script lists, {len(brackets)} brackets, longest list {max(map(len, sets))}")
