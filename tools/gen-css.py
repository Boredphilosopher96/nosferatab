#!/usr/bin/env python3
"""Writes engine/css/{prop,kw,prop_table}.blood from Blink's property and keyword lists.

Run from the repository root. Needs `pip install json5`.
"""
import pathlib, re
import json5

SRC, OUT = pathlib.Path("third_party/blink"), pathlib.Path("engine/css")

# Runtime features that are off in the pinned Chromium, from platform/runtime_enabled_features.json5
# (status "experimental", "test" or none). Their properties and keywords do not exist for a page.
OFF = """CSSAnimationNavigationBehavior CSSGridLanesLayout CSSHangingPunctuation CSSImageAnimation
CSSLinkParametersProperty CssMaxContentSizing OriginTrialsSampleAPI OverscrollAreas
SvgPathLengthCssProperty CSSTextDecorationSkipSpaces CSSTextSpacing CSSLineClampAsShorthand CSSLineClamp
RouteMatching CSSBorderRadiusSideShorthands CssSizeShrinkContent CSSCustomHighlightExtensions
CSSGridLanesCrossTrackReadingFlow CSSScrollSnapStopBefore CSSTextAlignMatchParent AppearanceBase
CSSUserSelectContain""".split()

# Longhands with a typed field in engine/style/computed.blood, by group. Every other longhand is kept as
# a generic value in Rare or RareInherited.
SIDES = ["top", "right", "bottom", "left"]
GROUPS = {
    "Box": "display position float clear box-sizing overflow-x overflow-y width height min-width min-height "
           "max-width max-height aspect-ratio vertical-align",
    "Surround": " ".join([f"margin-{s} padding-{s} {s}" for s in SIDES]),
    "Border": " ".join([f"border-{s}-width border-{s}-style border-{s}-color" for s in SIDES]
                       + [f"border-{v}-{h}-radius" for v in ("top", "bottom") for h in ("left", "right")]),
    "Flex": "flex-direction flex-wrap flex-grow flex-shrink flex-basis order align-items align-self "
            "align-content justify-content justify-items justify-self row-gap column-gap -webkit-box-align "
            "-webkit-box-pack -webkit-box-orient -webkit-box-direction -webkit-box-flex "
            "-webkit-box-ordinal-group -webkit-line-clamp",
    "Font": "-webkit-locale font-family font-size font-weight font-stretch font-style font-feature-settings "
            "font-kerning font-variant-caps font-variant-ligatures font-variant-numeric font-variant-east-asian "
            "font-variant-position font-synthesis-small-caps font-synthesis-weight font-synthesis-style "
            "font-variation-settings font-optical-sizing",
    "Text": "color line-height text-align white-space-collapse text-wrap-mode letter-spacing word-spacing "
            "text-indent direction visibility text-transform word-break overflow-wrap line-break hyphens tab-size text-align-last "
            "text-underline-offset",
    "Paint": "background-color opacity z-index text-decoration-line text-decoration-style text-decoration-color "
             "text-decoration-thickness outline-width outline-style outline-color outline-offset",
    "Grid": "grid-template-columns grid-template-rows grid-template-areas grid-auto-columns grid-auto-rows grid-auto-flow",
    "Place": "grid-row-start grid-row-end grid-column-start grid-column-end",
}
GROUP_OF = {n: g for g, ns in GROUPS.items() for n in ns.split()}

# Longhands applied first, in this order: later ones depend on them.
FIRST = """color-scheme zoom writing-mode direction text-orientation -webkit-locale font-family font-weight
font-stretch font-style font-size-adjust text-size-adjust font-size line-height accent-color color""".split()

RESOLVERS = ["none", "block-start", "block-end", "inline-start", "inline-end", "block", "inline",
             "start-start", "start-end", "end-start", "end-end"]
PHYSICAL = ["top", "right", "bottom", "left", "horizontal", "vertical",
            "top-left", "top-right", "bottom-right", "bottom-left"]
# Blink maps this logical pair in its property classes, outside logical_property_group.
EXTRA_PHYSICAL = {"contain-intrinsic-size": ["contain-intrinsic-width", "contain-intrinsic-height"]}


def word_hash(name):
    """`word_hash` in engine/css/props.blood."""
    b, n, all_ones = name.encode(), len(name), (1 << 64) - 1
    low = 0x2020202020202020
    h = n * 0x9E3779B97F4A7C15 & all_ones
    mix = lambda h, w: (h ^ w) * 0xFF51AFD7ED558CCD & all_ones
    load = lambda i, k: int.from_bytes(b[i:i + k], "little")
    if n >= 8:
        at = 0
        while at + 8 < n:
            h = mix(h, load(at, 8) | low)
            h ^= h >> 32
            at += 8
        h = mix(h, load(n - 8, 8) | low)
    elif n >= 4:
        h = mix(h, load(0, 4) << 32 | load(n - 4, 4) | low)
    elif n > 0:
        h = mix(h, b[0] << 16 | b[n // 2] << 8 | b[n - 1] | 0x202020)
    return h >> 40


def hash_table(names, size):
    slots = [0] * size
    for i, n in names:
        at = word_hash(n) % size
        while slots[at]: at = (at + 1) % size
        slots[at] = i
    return slots


def const(name):
    if name == "-infinity": return "MINUS_INFINITY"
    return re.sub(r"[^A-Z0-9]", "_", name.upper().lstrip("-"))


def consts(names, first):
    used, out = {}, []
    for i, n in enumerate(names):
        c = const(n)
        if c in used: raise SystemExit(f"{n!r} and {used[c]!r} both become {c}")
        used[c] = n
        out.append(f"pub const {c}: u16 = {i + first}")
    return out


def array(doc, name, kind, items, per=100):
    items, lines, line = list(items), [], ""
    for x in items:
        if line and len(line) + len(x) + 2 > per:
            lines.append("    " + line.rstrip())
            line = ""
        line += x + ", "
    if line: lines.append("    " + line.rstrip())
    return [f"/// {doc}", f"priv const {name}: [{kind}; {len(items)}] = ["] + lines + ["]", ""]


def quoted(xs): return [f'"{x}"' for x in xs]
def nums(xs): return [str(x) for x in xs]


HEAD = "Generated by tools/gen-css.py from Blink's lists. Do not edit."
props = [p for p in json5.loads((SRC / "css_properties.json5").read_text())["data"]
         if p.get("is_property", True) and p.get("runtime_flag") not in OFF and not p.get("alternative_of")]
keywords = [k if isinstance(k, str) else k["name"]
            for k in json5.loads((SRC / "css_value_keywords.json5").read_text())["data"]]
by_name = {p["name"]: p for p in props}
vendor = lambda n: (n.startswith("-"), n)
aliases = sorted((p["name"] for p in props if p.get("alias_for")), key=vendor)
short = sorted((p["name"] for p in props if p.get("longhands") or p["name"] == "all"), key=vendor)
rest = {p["name"] for p in props} - set(aliases) - set(short) - set(FIRST)
names = FIRST + sorted(rest, key=vendor) + short
ident = {n: i + 2 for i, n in enumerate(names)}
kw_id = {k: i + 1 for i, k in enumerate(keywords)}
# What the grammar allows for properties that are one word.
PLAIN_WORDS = {n: {w.strip() for w in right.split("|")} for n, right in (
    line.split(": ", 1) for line in pathlib.Path("tools/css-grammar.txt").read_text().splitlines()
    if re.fullmatch(r"[\w-]+: [\w-]+( \| [\w-]+)*", line))}
for n in GROUP_OF:
    if n not in ident: raise SystemExit(f"{n} is not a property")

physical = {}
for p in props:
    g = p.get("logical_property_group")
    if g and g["resolver"] in PHYSICAL: physical.setdefault(g["name"], []).append((PHYSICAL.index(g["resolver"]), p["name"]))
physical = {g: [n for _, n in sorted(v)] for g, v in physical.items()} | EXTRA_PHYSICAL

# Keywords that only a comment in css_properties.json5 or the parser's code names.
MORE_KEYWORDS = {"text-align": ["-webkit-match-parent"]}

flags, group, resolver, links, link_at, kws, kw_at = [0, 1], ["Rare"] * 2, [0, 0], [], [0, 0], [], [0, 0]
for n in names:
    p, f = by_name[n], 0
    g, internal, shorthand = p.get("logical_property_group"), n.startswith("-internal-"), n in short
    logical = bool(g) and g["resolver"] in RESOLVERS and not shorthand
    surrogate = p.get("surrogate_for")
    if surrogate and surrogate not in ident: surrogate = None
    if p.get("inherited"): f |= 1
    if shorthand: f |= 2
    if p.get("affected_by_all", True) and not shorthand and not internal: f |= 4
    if internal: f |= 8
    if p.get("computable", not shorthand) and not internal: f |= 16
    if logical: f |= 32
    if surrogate: f |= 64
    if n in GROUP_OF: f |= 128
    if p.get("valid_for_marker"): f |= 256
    flags.append(f)
    group.append(GROUP_OF.get(n, "RareInherited" if p.get("inherited") else "Rare"))
    resolver.append(RESOLVERS.index(g["resolver"]) if logical else 0)
    link_at.append(len(links))
    links += [ident[x] for x in (physical[g["name"]] if logical else [surrogate] if surrogate else p.get("longhands", []))]
    kw_at.append(len(kws))
    if p.get("field_template") == "keyword":
        on = [w for flag, ws in p.get("runtime_enabled_keywords", {}).items() if flag not in OFF for w in ws]
        words = {k for k in p.get("keywords", []) + on + MORE_KEYWORDS.get(n, [])}
        # Some that Blink stores can't be written.
        kws += sorted({kw_id[k] for k in words & PLAIN_WORDS.get(n, words)})
link_at.append(len(links))
kw_at.append(len(kws))


# The grammar, compiled to words that engine/css/grammar.blood interprets. A node is an operation
# number followed by its operands; children are given by their position in the array.
TYPES = """length lengthq lp lpq lpu lpn ln pct num np int alpha ap angle angle0 time resolution flex ratio
weight color colorq url string ident dashed family tag counter names display any lpanchor lpsize line sum sizesum oldlength palette lpz""".split()
KWS, TYPE, SEQ, ALT, ANY, ALL, OPT, REP, REPC, FUNC, EMIT, SKIP, SLASH, SKIP_COMMA, PUT_COMMA, COMMA, WRITTEN, REF = range(1, 19)
code, nodes = [0], {}


def emit(*words):
    if words not in nodes:
        nodes[words] = len(code)
        code.extend(words)
    return nodes[words]


def keyword(w):
    if w not in kw_id: raise SystemExit(f"grammar: no keyword {w!r}")
    return kw_id[w]


class Grammar:
    def __init__(self, text, rules):
        self.t, self.i, self.rules, self.text = re.findall(r"<[^>]*>|[-@~=%]?[@A-Za-z][-\w]*\(?|[~=],|\{[\d,]+\}|\|\|\||\|\||&&|\S", text), 0, rules, text

    def peek(self): return self.t[self.i] if self.i < len(self.t) else None
    def take(self):
        self.i += 1
        return self.t[self.i - 1]

    def whole(self):
        n = self.level(0)
        if self.peek(): raise SystemExit(f"grammar: {self.peek()!r} left in {self.text!r}")
        return n

    def level(self, k):
        if k == 3:
            parts = []
            while self.peek() not in (None, "]", ")", "|", "||", "|||", "&&"): parts.append(self.factor())
            if not parts: raise SystemExit(f"grammar: nothing where a term should be in {self.text!r}")
            return parts[0] if len(parts) == 1 else emit(SEQ, len(parts), *parts)
        parts = [self.level(k + 1)]
        written = False
        while self.peek() in (("|",), ("||", "|||"), ("&&",))[k]:
            written = self.take() == "|||"
            parts.append(self.level(k + 1))
        if len(parts) == 1: return parts[0]
        if k == 0:
            merged = []
            for p in parts:
                if merged and code[p] == KWS and code[merged[-1]] == KWS:
                    a = merged.pop()
                    ks = sorted(set(code[a + 2:a + 2 + code[a + 1]] + code[p + 2:p + 2 + code[p + 1]]))
                    merged.append(emit(KWS, len(ks), *ks))
                else: merged.append(p)
            return merged[0] if len(merged) == 1 else emit(ALT, len(merged), *merged)
        return emit(WRITTEN if written else (ANY, ALL)[k - 1], len(parts), *parts)

    def factor(self):
        n = self.atom()
        while self.peek() and (self.peek() in "?*+#" or self.peek()[0] == "{"):
            m = self.take()
            if m == "?": n = emit(OPT, n)
            elif m == "*": n = emit(REP, 0, 0xFFFF, n)
            elif m == "+": n = emit(REP, 1, 0xFFFF, n)
            else:
                op, lo, hi = REPC if m == "#" else REP, 1, 0xFFFF
                if m == "#" and self.peek() and self.peek()[0] == "{": m = self.take()
                if m[0] == "{":
                    b = m[1:-1].split(",")
                    lo, hi = int(b[0]), int(b[-1])
                n = emit(op, lo, hi, n)
        return n

    def atom(self):
        w = self.take()
        if w == "[":
            n = self.level(0)
            assert self.take() == "]", self.text
            return n
        if w == "/": return emit(SLASH)
        if w == ",": return emit(COMMA)
        if w == "~,": return emit(SKIP_COMMA)
        if w == "=,": return emit(PUT_COMMA)
        if w[0] == "<":
            name, *low = w[1:-1].split()
            return emit(TYPE, TYPES.index(name), 0 if not low else int(low[0]) + 1)
        if w[0] == "%":
            # Not pasted in but pointed to, so that a rule can hold itself inside a function.
            if w[1:] not in refs: refs.append(w[1:])
            return emit(REF, refs.index(w[1:]))
        if w[0] == "@": return Grammar(self.rules[w[1:]], self.rules).whole()
        if w[0] == "=": return emit(EMIT, keyword(w[1:]))
        if w[0] == "~": return emit(SKIP, keyword(w[1:]))
        if w[-1] == "(":
            n = self.level(0)
            assert self.take() == ")", self.text
            return emit(FUNC, keyword(w[:-1]), n)
        return emit(KWS, 1, keyword(w))


rules, grammar, refs = {}, {}, []
SHORT = {"!sides": 1, "!pair": 2, "!any": 3}
for line in pathlib.Path("tools/css-grammar.txt").read_text().splitlines():
    if not line or line[0] == "#": continue
    left, right = line.split(": ", 1)
    if left[0] == "@": rules[left[1:]] = right
    else:
        for n in left.split(", "):
            if n not in ident: raise SystemExit(f"grammar: no property {n!r}")
            grammar[ident[n]] = SHORT[right] if right[0] == "!" else Grammar(right, rules).whole()
named = {n: Grammar(rules[n], rules).whole() for n in ("color-fn", "bg-position", "bg-size", "tracks", "lines", "track", "image", "transform-fn", "palette")}
ref_at, done = [], 0
while done < len(refs):
    ref_at.append(Grammar(rules[refs[done]], rules).whole())
    done += 1
grammar_at = [0, 0]
for n in names:
    i = ident[n]
    if i not in grammar and n not in short and kw_at[i] == kw_at[i + 1] and not n.startswith("-internal-visited"):
        print("no grammar for", n)
    grammar_at.append(grammar.get(i, 0))


def lows(n):
    """The limits of the numbers under a node, whose sign the parser can't check when they are math."""
    op, kids = code[n], []
    if op == TYPE:
        name = TYPES[code[n + 1]]
        if name == "weight": return {2}
        return {code[n + 2]} if (TYPES.index(name) < TYPES.index("weight") or name in ("oldlength", "lpz")) and name not in ("alpha", "ratio") else set()
    if op in (SEQ, ALT, ANY, ALL, WRITTEN): kids = code[n + 2:n + 2 + code[n + 1]]
    elif op == OPT: kids = [code[n + 1]]
    elif op in (REP, REPC): kids = [code[n + 3]]
    elif op == FUNC: kids = [code[n + 2]]
    return set().union(*map(lows, kids))


limits = {n: lows(at) for n, at in grammar.items() if at > 3}
at_least_0 = sorted(n for n, k in limits.items() if k and 0 not in k and k != {2})
at_least_1 = sorted(n for n, k in limits.items() if k == {2})

light, dark = [0] * (len(keywords) + 1), []
for line in pathlib.Path("tools/css-colors.txt").read_text().splitlines():
    if line[0] == "#": continue
    n, *v = line.split()
    v = [int(x[1:], 16) for x in v]
    light[kw_id[n]] = v[0]
    if len(v) == 2: dark.append((kw_id[n], v[1]))

out = [f"/// Property numbers, for `match p.raw`. {HEAD}", "namespace nt.css.prop", "",
       "pub const UNKNOWN: u16 = 0", "/// Any custom property, `--*`.", "pub const CUSTOM: u16 = 1"]
(OUT / "prop.blood").write_text("\n".join(out + consts(names, 2)) + "\n")

out = [f"/// Keyword numbers, for `match k.raw`. {HEAD}", "namespace nt.css.kw", "", "pub const UNKNOWN: u16 = 0"]
(OUT / "kw.blood").write_text("\n".join(out + consts(keywords, 1)) + "\n")

n_props = len(names) + 2
computable = [n for n in sorted(names, key=vendor) if flags[ident[n]] & 16]
out = [f"/// The property and keyword tables behind `PropId` and `Kw`. {HEAD}", "namespace nt.css", "",
       "/// Property ids are below this number.", f"pub const PROP_COUNT: u16 = {n_props}",
       "/// Longhands that others depend on have ids from 2 up to this one, in the order to apply them.",
       f"pub const PROP_FIRST_END: u16 = {len(FIRST) + 2}",
       "/// Ids from here on are shorthands.", f"pub const PROP_SHORTHANDS: u16 = {ident[short[0]]}",
       "/// Grammars that code asks for by name.",
       *(f"priv const G_{const(n)}: u64 = {at}" for n, at in named.items()), ""]
out += array("By id, then the aliases.", "PROP_NAMES", "str", quoted(["", "--*"] + names + aliases))
out += array("What each alias stands for.", "PROP_ALIASES", "u16", nums(ident[by_name[a]["alias_for"]] for a in aliases))
out += array("Bits as in `PropId.is_inherited` and the functions after it.", "PROP_FLAGS", "u16", nums(flags))
out += array("Where the computed value lives.", "PROP_GROUPS", "Group", ["." + g for g in group])
out += array("How a logical property finds its physical one, as in `PropId.to_physical`.", "PROP_RESOLVERS", "u8", nums(resolver))
out += array("Start of each property's part of `PROP_LINKS`.", "PROP_LINK_AT", "u16", nums(link_at))
out += array("Longhands of a shorthand, physical twins of a logical property, target of a surrogate.",
             "PROP_LINKS", "PropId", [f"PropId {{ raw: {x} }}" for x in links])
out += array("Start of each property's part of `PROP_KWS`.", "PROP_KW_AT", "u16", nums(kw_at))
out += array("Allowed keywords of properties that take one keyword and nothing else, ascending.", "PROP_KWS", "u16", nums(kws))
out += array("Open addressing by the hash of the lowercase name.", "PROP_SLOTS", "u16",
             nums(hash_table([(ident[n], n) for n in names] + [(n_props + i, a) for i, a in enumerate(aliases)], 2048)))
out += array("Longhands in the order getComputedStyle lists them.", "COMPUTED_PROPS", "PropId",
             [f"PropId {{ raw: {ident[n]} }}" for n in computable])
initial = dict(l.split(": ", 1) for l in pathlib.Path("tools/css-initial.txt").read_text().splitlines() if l[0] != "#")
out += array("The computed initial value of longhands, by id. Empty for the ones that no script can read.", "PROP_INITIAL", "str",
             quoted(["", ""] + [initial.get(n, "").replace('"', '\\"') for n in names]))
out += array("By id.", "KW_NAMES", "str", quoted([""] + keywords))
out += array("Open addressing by the hash of the lowercase name.", "KW_SLOTS", "u16",
             nums(hash_table([(i, k.lower()) for k, i in kw_id.items()], 4096)))
out += array("Colors as 0xRRGGBBAA, by keyword. 0 for `transparent` and for keywords that are not colors.",
             "KW_COLORS", "u32", [f"0x{c:08x}" for c in light])
out += array("System colors that differ in dark mode, ascending.", "DARK_KWS", "u16", nums(k for k, _ in sorted(dark)))
out += array("Their dark values.", "DARK_COLORS", "u32", [f"0x{c:08x}" for _, c in sorted(dark)])
out += array("The compiled grammar of tools/css-grammar.txt.", "GRAMMAR", "u16", nums(code))
out += array("Where the rules start that others point to with `%name`.", "GRAMMAR_REFS", "u16", nums(ref_at))
out += array("Where each property's grammar starts. For a shorthand, 1 is `!sides`, 2 `!pair`, 3 `!any`.",
             "GRAMMAR_AT", "u16", nums(grammar_at))
out += array("Properties whose numbers are never negative, ascending. `calc()` is held to that too.", "AT_LEAST_0", "u16", nums(at_least_0))
out += array("Those whose numbers are 1 or more.", "AT_LEAST_1", "u16", nums(at_least_1))
(OUT / "prop_table.blood").write_text("\n".join(out).rstrip() + "\n")
print(len(code), "grammar words,", len(names), "properties,", len(aliases), "aliases,", len(keywords), "keywords")
