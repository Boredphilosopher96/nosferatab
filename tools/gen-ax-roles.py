#!/usr/bin/env python3
"""Writes engine/inspect/ax_roles.blood from Blink's list of ARIA roles and Chromium's tables of accessibility
roles. Run from the repository root."""
import pathlib, re

SRC = pathlib.Path("third_party/blink")

def text(name): return re.sub(r"//.*$", "", (SRC / name).read_text(), flags=re.M)

enum = re.search(r"^enum Role \{(.*?)^\}", text("ax_enums.mojom"), re.M | re.S)[1]
number = {n: int(v) for n, v in re.findall(r"\bk(\w+) = (\d+)", enum)}

def const(name):
    name = name.replace("MathML", "Mathml")
    return re.sub(r"([a-z])([A-Z])", r"\1_\2", name).upper()

# ARIA roles

aria = text("aria_properties.json5")
attributes, roles = aria[:aria.index("roles: [")], aria[aria.index("roles: ["):]

def words(block, key):
    m = re.search(rf'"?{key}"?:\s*(?:\[(.*?)\]|"([^"]*)")', block, re.S)
    return [] if not m else re.findall(r'"([^"]+)"', m[1]) if m[1] is not None else [m[2]]

def entries(part):
    """Every object that starts with a name, with its nested objects."""
    for m in re.finditer(r'\{\s*name:', part):
        depth, at = 0, m.start()
        while True:
            depth += {"{": 1, "}": -1}.get(part[at], 0)
            at += 1
            if depth == 0: break
        yield part[m.start():at]

internal, flags, spoken = {}, {n: set() for n in number}, {}
for block in entries(roles):
    name = re.search(r'name:\s*"([^"]+)"', block)[1]
    if "abstract: true" in block: continue
    made = [n[1:] for n in words(block, "internalRoles")] or [name[0].upper() + name[1:]]
    internal[name] = made
    named = words(block, "nameFrom")
    implied = re.search(r'"?implicitValues"?:\s*\{(.*?)\}', block, re.S)
    values = dict(re.findall(r'"(aria-[a-z]+)":\s*"?([a-z0-9]+)"?', implied[1])) if implied else {}
    for n in made:
        # The first name wins: `img` and `presentation` are only aliases.
        if "deprecated: true" not in block: spoken[n] = name
        if "contents" in named: flags[n].add("FROM_CONTENTS")
        if "prohibited" in named: flags[n].add("NO_NAME")
        if values.get("aria-orientation"): flags[n].add(values["aria-orientation"].upper())
        if values.get("aria-valuemin") == "0" and values.get("aria-valuemax") == "100": flags[n].add("TO_100")
        if values.get("aria-live"): flags[n].add(values["aria-live"].upper())
        if values.get("aria-atomic") == "true": flags[n].add("ATOMIC")
        if values.get("aria-haspopup") == "listbox": flags[n].add("OPENS_LISTBOX")
for block in entries(attributes):
    name = re.search(r'name:\s*"([^"]+)"', block)[1]
    flag = {"aria-expanded": "MAY_EXPAND", "aria-orientation": "MAY_ORIENT", "aria-required": "MAY_REQUIRE",
            "aria-multiselectable": "MAY_MULTISELECT"}.get(name)
    if flag:
        for role in words(block, "supportedOnRoles"):
            for n in internal.get(role, []): flags[n].add(flag)

# Chromium's role sets

sets = text("ax_role_properties.cc")
for flag, name in {"CONTROL": "IsControl", "CLICKABLE": "IsClickable", "IMAGE_LIKE": "IsImage", "HEADING_LIKE": "IsHeading",
                   "LINK_LIKE": "IsLink", "RANGE": "IsRangeValueSupported", "READONLY": "IsReadOnlySupported",
                   "TABLE_LIKE": "IsTableLike", "ROW_LIKE": "IsTableRow", "CELL_LIKE": "IsCellOrTableHeader",
                   "FIELD": "IsTextField", "COMBO": "IsComboBox", "TEXT_LIKE": "IsText"}.items():
    body = re.search(rf"^bool {name}\((?:const )?ax::mojom::Role role\) \{{(.*?)^\}}", sets, re.M | re.S)[1]
    yes = body[:body.index("return true")]
    for n in re.findall(r"Role::k(\w+)", yes):
        if n in number: flags[n].add(flag)

# always_included_computed_roles in AXNodeObject::ShouldIncludeBasedOnSemantics.
for n in """Abbr Application Article Audio Banner Blockquote Code Complementary ContentDeletion ContentInfo ContentInsertion
    Definition DescriptionList Details Dialog DocAcknowledgments DocAfterword DocAppendix DocBibliography DocChapter
    DocConclusion DocCredits DocEndnotes DocEpilogue DocErrata DocForeword DocGlossary DocIntroduction DocPart DocPreface
    DocPrologue DocToc Emphasis Figcaption Figure Footer Form Header List ListItem Main Mark Math Meter MenuBar MenuItem
    MenuItemCheckBox MenuItemRadio MenuListOption MenuListPopup Navigation PluginObject ProgressIndicator Region Ruby
    Search Section Splitter Subscript Superscript Strong Term Time Video""".split() + [n for n in number if n.startswith("MathML")]:
    flags[n].add("KEPT")
# The roles that AXObject::SupportsNameFromContents names from their content while it works out another name.
for n in """Abbr Canvas Caption Code ContentDeletion ContentInsertion Definition Details DescriptionList Emphasis Figcaption
    Footer GenericContainer Group InlineTextBox LabelText LayoutTable LayoutTableRow Legend List ListItem Mark None Paragraph
    Region Ruby Section SectionWithoutName Strong Subscript Superscript SvgRoot Time""".split():
    flags[n].add("CONTENTS_INSIDE")
for n in "DisclosureTriangle DisclosureTriangleGrouped LayoutTableCell LineBreak ListMarker StaticText Term Math".split():
    flags[n].add("FROM_CONTENTS")
# AXObject::IsTableLikeRole and its neighbors.
for n, f in {"LayoutTable": "TABLE_LIKE", "LayoutTableRow": "ROW_LIKE", "LayoutTableCell": "CELL_LIKE"}.items(): flags[n].add(f)
for n in "DisclosureTriangle DisclosureTriangleGrouped ListItem".split(): flags[n].add("MAY_EXPAND")

order = sorted({f for s in flags.values() for f in s})
size = max(number.values()) + 1
out = ["/// Accessibility roles, generated by tools/gen-ax-roles.py from Chromium's lists. Do not edit.",
       "/// Numbers are those of `ax.mojom.Role`, which CDP calls `chromeRole`.",
       "namespace nt.inspect.role", ""]
out += [f"pub const {const(n)}: u8 = {v}" for n, v in sorted(number.items(), key=lambda x: x[1])]
out += ["", "// What Chromium's role tables say about a role."]
out += [f"pub const {f}: u32 = {1 << i}" for i, f in enumerate(order)]
out += ["", "/// The name that CDP shows, by role. Roles without an ARIA name show Chromium's own.",
        f"pub const NAMES: [str; {size}] = ["]
by = {v: n for n, v in number.items()}
for i in range(size): out.append(f'    "{spoken.get(by[i], by[i]) if i in by else ""}",')
out += ["]", "", f"pub const FLAGS: [u32; {size}] = ["]
row = [sum(1 << order.index(f) for f in flags[by[i]]) if i in by else 0 for i in range(size)]
out += ["    " + ", ".join(map(str, row[i:i + 12])) + "," for i in range(0, size, 12)] + ["]"]
table = sorted((name, number[made[0]]) for name, made in internal.items())
out += ["", "/// ARIA role names, sorted, with the role that each gives.", f"pub const ARIA: [(str, u8); {len(table)}] = ["]
out += [f'    ("{n}", {v}),' for n, v in table] + ["]"]
pathlib.Path("engine/inspect/ax_roles.blood").write_text("\n".join(out) + "\n")
print(len(number), "roles,", len(table), "ARIA names,", len(order), "flags")
