# Architecture

This is the short version, so that work can start. Interfaces, budgets and the agent surface follow
in the next pull request.

## Decision

We build our own engine in Blood and take from Chromium the parts where only the same code gives the
same result: V8 for JavaScript, and Skia, HarfBuzz and ICU for pixels and text. Layout ports the
algorithms of Blink's LayoutNG, including its 1/64 px arithmetic. Pixels come from Skia's CPU backend,
and the reference Chromium also runs with software raster, so equal input can give equal pixels.

## Dependency order

A package may use only packages above it.

| Order | Package | Directory | Job |
|---|---|---|---|
| 1 | `nt.base` | `engine/base` | Ids, lengths, geometry, atoms, feature ledger, trace clock |
| 2 | `nt.dom` | `engine/dom` | Document tree |
| 2 | `nt.css` | `engine/css` | CSS tokenizer, parser, selectors, values |
| 2 | `nt.net` | `engine/net` | Loading, cache, cookies, interception, request log |
| 2 | `nt.text` | `engine/text` | Font matching, shaping cache, line breaks |
| 3 | `nt.html` | `engine/html` | HTML tokenizer and tree builder |
| 3 | `nt.style` | `engine/style` | Cascade, computed styles, invalidation |
| 4 | `nt.layout` | `engine/layout` | Boxes and fragments |
| 5 | `nt.paint` | `engine/paint` | Display list and damage |
| 5 | `nt.script` | `engine/script` | DOM bindings, event loop, web APIs |
| 6 | `nt.page` | `engine/page` | One page's lifecycle, frames, input, readiness |
| 7 | `nt.inspect` | `engine/inspect` | Styles, boxes, accessibility, timings for agents |
| 2 | `nt.proto` | `agent/proto` | Commands, results and events as plain data |
| 3 | `nt.capture`, `nt.cdp`, `nt.mcp` | `agent/*` | Encoding and compare; protocol servers |
| 8 | `nosferatab` | `app` | Executable: broker, workers, command line |

`native/*` holds V8, Skia, text, TLS and assembly with their bindings. Engine packages do not depend
on it. They declare services (`Js`, `Raster`, `Shaper`, `Fetcher`), and `app` provides the native
layers. Tests provide deterministic ones, so the engine is testable on Linux.
