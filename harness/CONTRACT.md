# Browser command contract

The harness can test any browser that offers this command. For a browser that doesn't, pass a command template instead
(see [Templates](#templates)).

```
BROWSER capture URL --viewport WIDTHxHEIGHT --dpr N --wait load --out DIR
```

`WIDTH` and `HEIGHT` are CSS pixels. `DIR` exists before the command starts. The browser writes these files into it:

| File | Content |
| --- | --- |
| `screenshot.png` | The viewport at the scroll position the page left it in: `WIDTH*N` x `HEIGHT*N` pixels, 8 bits per channel, sRGB, not interlaced |
| `geometry.json` | The box of every element |
| `styles.json` | The computed style of every element |
| `report.json` | Optional. What the browser knows it got wrong: `{ "exact": false, "gaps": [{ "what": "css.property.quotes", "impact": "visual" }] }` |

A file may be left out while the engine can't produce it. The harness reports that check as `missing`, which fails the case
unless the run leaves the check out with `--require`. Other files in `DIR` are ignored.

Exit codes: `0` success, `2` bad arguments, `3` load failure, `4` timeout. Anything else is reported as a crash.

## When to capture

1. The `load` event has fired.
2. The `html` element no longer has the class `reftest-wait`. Fixtures with asynchronous work remove it when they are done.
3. `document.fonts.ready` has resolved and every image has been decoded.
4. Two animation frames have passed.

Rendering settings: light color scheme, no LCD text antialiasing, and no visible scrollbars, which take no layout space.
Fixtures are loaded from `file:` URLs, and nothing they use needs a network. `file:` pages may load fonts and images from
their parent folder.

## Element paths

Both JSON files identify an element by its path. The root is `html`. Every other element adds `>name[i]`, where `name` is
its local name and `i` is its 1-based position among **all** element children of its parent. So `body` is `html>body[2]` when
there is a `head`, which there always is. Children of an open shadow root come after the host's path plus `>#shadow`, as in
`html>body[2]>x-card[1]>#shadow>div[2]`.

Elements are listed in document order, with a host's shadow tree before its own children. `head`, `script`, `style`,
`template` and `noscript` are left out, along with everything inside them, but they still count for `i`. Elements that
aren't rendered are listed.

## geometry.json

```json
{
  "format": 1,
  "viewport": { "width": 800, "height": 600, "dpr": 1 },
  "title": "Nested boxes",
  "elements": [
    {
      "path": "html>body[2]>p[1]", "id": "intro", "class": "lead",
      "box": [8, 16, 784, 18],
      "client": [0, 0, 784, 18],
      "scroll": [0, 0, 784, 18],
      "text": [{ "text": "Hello", "rects": [[8, 16, 36.4531, 18]] }]
    }
  ]
}
```

All values are CSS pixels, rounded to 4 decimals. A rectangle is `[left, top, width, height]` relative to the viewport,
after transforms.

| Field | Meaning |
| --- | --- |
| `id`, `class` | Optional. Used only to make reports readable |
| `box` | `getBoundingClientRect()` |
| `rects` | `getClientRects()`. Present only when it doesn't hold exactly one rectangle: an inline box split over lines, or `[]` for no box |
| `client` | `[clientLeft, clientTop, clientWidth, clientHeight]` |
| `scroll` | `[scrollLeft, scrollTop, scrollWidth, scrollHeight]` |
| `text` | One entry for each child text node that isn't only white space: the first 40 characters of its trimmed data, and the `getClientRects()` of a range over the whole node. Left out when there are none |

## styles.json

```json
{
  "format": 1,
  "defaults": { "color": "rgb(0, 0, 0)", "display": "block" },
  "elements": [
    { "path": "html", "style": {} },
    { "path": "html>body[2]", "style": { "color": "rgb(20, 20, 20)" }, "pseudo": { "::before": { "display": "inline" } } }
  ]
}
```

An element's value for a property is `style[property]`, or `defaults[property]` when `style` doesn't have it. The harness
resolves both sides before comparing, so an engine can choose its own defaults, or leave `defaults` empty and write every
property on every element.

- Values are what `getComputedStyle(element).getPropertyValue(property)` returns in Chromium. Only longhands count.
- `REQUIRED_STYLES` in [compare.mjs](runner/lib/compare.mjs) lists the properties that every element must have. Any other
  property is compared when it is reported, and otherwise lowers `coverage` in the report without failing the case.
- `pseudo` holds `::before` and `::after` when their `content` generates a box, and `::marker` on list items.
- `"cut": true` stands where the file had reached 128 MB before this element. Its `style` is empty then and says nothing.
- The URL of the `fixtures/` folder is written as `{fixtures}/` inside values.

## Producing the JSON in the page

[snapshot.js](runner/lib/snapshot.js) is an expression that returns `{ geometry, styles }`. The references are made with it. An
engine with the DOM APIs it uses can evaluate it after step 4 and write the two halves to the two files.

## Templates

A command that contains `{url}`, `{out}` or `{screenshot}` is run as written, with these placeholders filled in: `{url}`,
`{width}`, `{height}`, `{dpr}`, `{out}` (the folder) and `{screenshot}` (`{out}/screenshot.png`). Words are split on spaces
and quotes are honoured. No shell is involved.

```
--browser 'chrome --headless --screenshot={screenshot} --window-size={width},{height} {url}'
```
