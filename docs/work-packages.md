# Work packages

Each package is one thread's work and usually several small pull requests. **M** is medium and **L**
is low difficulty. "Needs" lists what must be merged first; what is only specified, not built, can be
replaced by a test layer. Blink paths are under `third_party/blink/renderer/` at Chromium
161.0.8219.4, readable at
`https://raw.githubusercontent.com/chromium/chromium/161.0.8219.4/third_party/blink/renderer/<path>`.

## Milestone 1: one page, end to end

```sh
nosferatab capture file:///…/page.html --viewport 1280x720 --dpr 1 --out out/
```

On an Apple silicon Mac this loads a local page, runs its inline and `file:` scripts, lays it out,
and writes the four files. **It is done when**, for the harness fixtures that use only block flow, inline text,
margins, padding, borders, colors and font properties:

- computed styles and every box equal Chromium's exactly;
- pixels outside text are equal exactly, and text is equal or within a tolerance the harness records;
- at least one fixture builds part of its document from JavaScript and reads
  `getBoundingClientRect()`;
- CI proves it on macOS arm64, and the run is faster and smaller than Chromium's.

### Wave 1: all can start now

| Package | Directory | Size | Needs | Scope |
|---|---|---|---|---|
| `native-libs` (in progress) | `native/*` | M | — | V8, Skia, HarfBuzz, ICU and libcurl linked. Implements `Js`, `Raster`, `Shaper`, `Fetcher` |
| `harness` (in progress) | `harness` | M | — | Fixtures, Chromium references, runner, benchmarks |
| `html-parser` (merged) | `engine/html` | M | — | Tokenizer, tree builder, fragments, serializer. Check with html5lib-tests |
| `css-parser` (in progress) | `engine/css` | M | — | Tokenizer, rules, `@media`, selectors: parse, specificity, match |
| `capture` (in progress) | `agent/capture` | L | — | PNG, exact and tolerant compare, changed regions |
| `style-properties` | `engine/css`, `engine/style` | M | — | [Notes](#style-properties) |
| `style-cascade` | `engine/style` | M | `css-parser` | [Notes](#style-cascade) |
| `text` | `engine/text` | M | — | [Notes](#text) |
| `layout-block` | `engine/layout` | M | — | [Notes](#layout-block) |
| `layout-inline` | `engine/layout/inline` | M | — | [Notes](#layout-inline) |
| `paint` | `engine/paint` | M | — | [Notes](#paint) |
| `script-dom` | `engine/script` | M | — | [Notes](#script-dom) |
| `event-loop` | `engine/script` | M | — | [Notes](#event-loop) |
| `page-pipeline` | `engine/page` | M | — | [Notes](#page-pipeline) |
| `cli` | `app` | L | `page-pipeline` | Arguments, `capture`, exit codes, `report.json`. The only place that provides native layers |
| `snapshot-json` | `engine/inspect` | L | `page-pipeline` | `geometry.json` and `styles.json` as in `harness/CONTRACT.md` |

If threads are scarce, start `layout-block`, `layout-inline`, `style-properties` and `script-dom`
first. They are the longest path.

### Notes for wave 1

#### style-properties

Generate the property table from `third_party/blink/css_properties.json5`: id, name, inherited or not,
initial value, group, shorthand members, and the parser to call. Properties we don't support yet stay
in the table, so that using one makes a ledger entry with its name. Then parse tokens to typed values:
lengths in every unit, `calc()`, colors in every syntax, keywords, fonts, the `flex`, `border`,
`background`, `margin` and `padding` shorthands. Serialize computed values as `getComputedStyle` does.
Read `core/css/properties/css_parsing_utils.cc`, `core/css/properties/longhands/`.

#### style-cascade

Rule buckets by rightmost id, class and tag. Cascade by origin, layer, specificity and order, with
`!important`, `inherit`, `initial`, `unset`, `revert` and custom properties. Interned groups
(`computed.blood`). `third_party/blink/html.css` as the user agent sheet, parsed once per process.
Keep, for each element on request, the list of declarations that matched, with their `Source`, since
the `style` command needs winners and losers. Then invalidation from the change log, and `Damage`.
Read `core/css/resolver/style_cascade.cc`, `style_resolver.cc`, `core/css/rule_feature_set.cc`.

#### text

Family list to `FontId`, with generic families as Chromium maps them on macOS. Metrics rounded as in
`platform/fonts/simple_font_data.cc`. Split text by script, direction and font fallback. A shaping
cache keyed by word, font and features, limited in size. Line-break opportunities adjusted for
`word-break`, `overflow-wrap` and `white-space`. Test with `Shaper.Boxes`.

#### layout-block

Owns the shared parts of the package: box generation from styles (`display`, anonymous boxes, text
collapse), the `Space` to `Fragment` recursion with an explicit depth limit, and the result cache.
Then block flow: margin collapsing, `auto` margins, percentages, min and max sizes, `box-sizing`,
replaced elements, floats and `clear`, block formatting contexts, relative positioning. Read
`core/layout/block_layout_algorithm.cc`, `length_utils.cc`, `exclusions/exclusion_space.cc`,
`geometry/margin_strut.h`.

#### layout-inline

Agree on box generation with `layout-block` on the first day; that thread owns the types. Collect a
block's inline content into one string with items, collapse white space across elements, shape, break
into lines, then place: line height, `vertical-align`, `text-align`, inline blocks, inline borders and
padding, `letter-spacing`, atomic inlines, `<br>`. Read `core/layout/inline/inline_items_builder.cc`,
`line_breaker.cc`, `inline_layout_algorithm.cc`, `inline_box_state.cc`.

#### paint

Paint order as in CSS 2 appendix E, with stacking contexts. Backgrounds, borders of every style and
radius, text, decorations, overflow clips, opacity, visibility, canvas background propagation. Pixel
snapping through `nt.base.Rect.pixel_snapped`, applied where Blink applies it. Writers for every
operation in `ops.blood`. Split into tiles, replay them in parallel, and join them. Read
`core/paint/box_fragment_painter.cc`, `box_painter_base.cc`, `box_border_painter.cc`,
`text_painter.cc`, `paint_layer_painter.cc`.

#### script-dom

The interface table and `host_call`. First set: `EventTarget`, `Node`, `Element`, `Document`,
`HTMLElement` and its common subclasses, `Text`, `DocumentFragment`, `NodeList`, `HTMLCollection`,
`DOMTokenList`, `CSSStyleDeclaration`, `getComputedStyle`, `DOMRect`, `innerHTML`, `querySelector*`,
`getBoundingClientRect`, `offset*`, `client*`, `scroll*`, `console`. Geometry getters first bring
layout up to date through `nt.page`. Wrapper groups as in section 5 of the architecture. Test with a
scripted `Js` layer that calls `host_call` directly, then on real V8. An unknown property that looks
like a web API gets a ledger entry.

#### event-loop

Task queues, microtask checkpoints, timers, `requestAnimationFrame`, `queueMicrotask`, event dispatch
with capture, bubble, `once`, `passive` and shadow retargeting, `DOMContentLoaded` and `load` order,
classic, `defer`, `async` and module scripts, MutationObserver delivery, real and virtual time. Read
`core/dom/events/event_dispatcher.cc`, `core/script/script_loader.cc`.

#### page-pipeline

Drains the change log into style invalidation, script and resource tasks. Brings style, layout and
paint up to date only as far as a caller needs. Loads `file:` and `data:` URLs, style sheets
included. Knows when the page is `load`, `idle` and `stable`. Measures each stage. Resizes.

## Wave 2: typical app pages, driven by agents

| Package | Directory | Size | Needs | Scope |
|---|---|---|---|---|
| `layout-flex` | `engine/layout/flex` | M | `layout-block` | Full flexbox, `gap`, baselines. `core/layout/flex/` |
| `layout-grid` | `engine/layout/grid` | M | `layout-block` | Track sizing, placement, areas, `minmax`, `auto-fit`, subgrid. `core/layout/grid/` |
| `layout-positioned` | `engine/layout` | M | `layout-block` | Absolute, fixed, sticky. `out_of_flow_layout_part.cc` |
| `scrolling` | `engine/layout`, `engine/page` | M | `layout-positioned` | Scroll containers, offsets, overlay scrollbars, `scrollIntoView`, scroll events |
| `images` | `engine/page`, `engine/paint` | M | `paint` | `<img>`, `srcset`, background images, sizing, `object-fit` |
| `paint-effects` | `engine/paint`, `native/skia` | M | `paint` | Gradients, shadows, transforms, filters, blend modes, clip paths, masks |
| `web-fonts` | `engine/text`, `engine/page` | M | `text` | `@font-face`, `font-display`, `unicode-range`, `document.fonts` |
| `forms` | `engine/page`, `engine/paint` | M | `layout-inline` | Inputs, buttons, checkboxes, select, textarea with Chromium's look; editing, selection, validation, submit |
| `input` | `engine/page` | M | `event-loop` | Hit testing; mouse, wheel and key events; focus; hover and active states |
| `network` | `engine/net` | M | `native-libs` | http and https, redirects, cookies, cache, CORS, interception, timing |
| `fetch-api` | `engine/script` | M | `network` | `fetch`, XHR, `FormData`, `Blob`, `URL`, streams, abort, WebSocket |
| `navigation` | `engine/page`, `engine/script` | M | `network` | Links, history and `location` across documents, frames |
| `storage` | `engine/script` | L | `script-dom` | `localStorage`, `sessionStorage`, `document.cookie` |
| `web-apis` | `engine/script` | M | `script-dom` | Resize, Intersection and Mutation observers, `matchMedia`, `Range`, `Selection`, `performance`, `crypto`, message channels, `location` and `history` within one document |
| `cssom` | `engine/script` | M | `web-apis`, `style-cascade` | `document.styleSheets`, `insertRule`, `new CSSStyleSheet()`, `adoptedStyleSheets`, which Emotion and styled-components render through |
| `cdp` | `agent/cdp` | M | `cli` | Socket and pipe transport, sessions, the domains in the agent surface. Done when plain Playwright scripts pass |
| `mcp` | `agent/mcp` | L | `cli` | The agent tools, on Blood's `mcp` package |
| `actions` | `engine/page` | M | `input` | Click, fill and the rest, with checks for visible, enabled, stable and not covered |
| `inspect-style` | `engine/inspect` | M | `style-cascade` | Winning and losing rules; box model; why this size; what covers it |
| `a11y` | `engine/inspect` | M | `script-dom` | Roles, names and states; outline with references |
| `visual-diff` (done) | `engine/inspect`, `agent/capture` | M | `inspect-style` | Changed regions to elements to style changes |
| `lanes` | `app` | M | `cdp`, `mcp` | One process built as a C `main` plus the Blood library; lanes with up to four contexts; `--isolation`; watchdog, `stalled_ms`, `crashed`; sandbox. Measures 1, 10 and 50 contexts |
| `video-out` | `agent/capture`, `engine/paint`, `native` | M | `paint` | Frame sinks, strip hashes, H.264 through VideoToolbox into fragmented MP4, contact sheets, CDP screencast |
| `lazy-interfaces` | `native/v8` | M | `script-dom` | Interface templates built on first use. Measured to beat a startup snapshot |

## Wave 3: depth and speed

| Package | Directory | Size | Needs | Scope |
|---|---|---|---|---|
| `incremental` (layout done) | `engine/style`, `engine/layout`, `engine/paint` | M | Wave 2 layout | Reuse on small changes, to the budgets |
| `animations` | `engine/style`, `engine/page` | M | `paint-effects` | Transitions, keyframes, Web Animations, virtual time |
| `layout-table` | `engine/layout/table` | M | `layout-block` | `core/layout/table/` |
| `svg` | `engine/svg`, `engine/layout`, `engine/paint` | M | `paint-effects` | Inline SVG and SVG images: shapes, paths, text, gradients, `use` |
| `shadow-dom` | `engine/dom`, `engine/style`, `engine/script` | M | `script-dom` | Shadow trees, slots, custom elements, adopted sheets |
| `canvas-2d` (done) | `engine/canvas`, `engine/script`, `native/skia` | M | `script-dom` | The 2D context |
| `perf-report` | `engine/inspect` | M | `incremental` | Forced layouts with call sites, long tasks, CPU profile, heap |
| `writing-modes` (started) | `engine/layout` | M | `layout-inline` | Vertical text, right-to-left layout, multi-column |
| `workers` (started) | `engine/script` | M | `fetch-api` | Web workers, moving objects to them |
| `reference-check` (done) | `agent/capture`, `app` | L | `cdp` | `compare --reference chromium` |
| `hot-spots` | `native/asm` | M | `incremental` | Assembly where a profile shows it pays |
| `fuzzing` (started) | all parsers | L | Wave 1 | Fuzz tests for HTML, CSS, display list, CDP input |

## How the work is run

- **One owner per directory at a time.** When two packages share one, the first named in the notes
  owns its types.
- **Fixtures first.** Add the harness fixtures for your package, watch them fail, then build.
- **Integrate daily.** `main` always builds, because the merge queue tests every combination first.
  `capture` works on `main` from the day `cli` lands.
- **Shared files are append-only in practice:** `ops.blood`, `js.blood`, `computed.blood` and
  `commands.blood` change in small pull requests of their own, merged ahead of the work that uses them.
