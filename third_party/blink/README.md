Unmodified data files from Chromium 161.0.8219.4, the version pinned in `harness/chromium.json`.
Generators in `tools/` read them. What a file's header says about its license counts. `html.css` and
`quirks.css` are under the LGPL, version 2 or later (`LICENSE.LGPL-2`), and all others under BSD licenses
(`LICENSE`, and for `svg.css` the one at its top). `PORTED.md` lists the originals that the engine follows.

| File | Path under `third_party/blink/renderer/core/` |
|---|---|
| `html_tag_names.json5`, `html_attribute_names.json5` | `html/` |
| `svg_tag_names.json5`, `svg_attribute_names.json5` | `svg/` |
| `mathml_tag_names.json5`, `mathml_attribute_names.json5` | `mathml/` |
| `html.css` (the user agent style sheet), `input_multiple_fields.css` (always added to it), `quirks.css` (added in quirks mode) | `html/resources/` |
| `svg.css`, `marker.css` (for list markers), `fullscreen.css`, `transition.css` | `css/` |
| `css_properties.json5`, `css_value_keywords.json5` | `css/` |
| `aria_properties.json5` | `html/` |

`ax_enums.mojom` and `ax_role_properties.cc` come from `ui/accessibility/`.
