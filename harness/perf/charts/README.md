# SVG charts

Dashboards of three SVG charts each, drawn by Recharts, D3, visx and Highcharts from the same data with thousands of points. `drive.mjs` uses them the way a person would, once in the pinned Chromium and once in Nosferatab, and compares pictures, boxes, time and memory.

```sh
tools/build.sh
node harness/perf/charts/drive.mjs --browser out/nosferatab
node harness/perf/charts/drive.mjs --browser out/nosferatab --only d3 --no-chrome
```

The first run installs the libraries with npm. Everything lands in `harness/out/charts`, or in `--out DIR`: the pictures and boxes of each browser, `diff-*.png` with the differing pixels in red, and `report.json`.

| Column | What is timed |
|---|---|
| Load | `page.goto`, with the bundle, its first render and the first layout |
| Update, script only | the library's own work after new data |
| Update with layout | the same, until a script that reads a box has its answer |
| Picture after a change | a screenshot right after new data |
| Move of the mouse | one `mouse.move` over a chart with a tooltip and a crosshair |
| CPU | of all processes of the browser |
| Memory | of all processes at the end, as `../treemem.c` counts it |

A pixel counts as different from 3 of 255 levels on, a box from 1/64 px on.

Time only builds from `tools/build.sh`, and on a machine that does nothing else.

The libraries come from npm and are not part of this repository. Highcharts is not free software: its license allows trying it out, other uses need a license from Highsoft. Never commit `node_modules` or `dist`.
