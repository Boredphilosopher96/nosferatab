# A heavy dashboard

**Does the browser hold up on a real analytics app?** Small pages don't answer that. This app has what makes such apps heavy:

100,000 rows (24 MB of JSON) in one zustand store; a virtual TanStack table and an AG Grid; canvas charts (ECharts,
Chart.js, uPlot) and SVG ones (Recharts); filters, dates, menus and dialogs (Radix, react-day-picker, dnd-kit); live updates;
observers; a web worker; print and small-window media queries. React 19, production build. The data is made up, and the same on every run.

```sh
node harness/perf/dashboard/drive.mjs --browser out/nosferatab            # all steps, about 2 minutes
node harness/perf/dashboard/drive.mjs --browser out/nosferatab --steps analysis --rows 5000 # calendar, filters, dragging, print
node harness/perf/dashboard/drive.mjs --browser out/nosferatab --rows 5000 --only 7
node harness/perf/dashboard/drive.mjs --browser out/nosferatab --soak 100 # memory over 100 more rounds
```

The first run installs the pinned npm packages. Through Playwright, in `chrome-headless-shell` and in Nosferatab, it
compares after each step the picture, every element's box, the table's text, time to settle, time for a picture, CPU and
memory. `harness/out/dashboard` holds the pictures, the pixels that differ (`diff-NN.png`) and `report.json`.

- `--no-worker` does the sums on the page's thread.
- `--motion` lets charts animate. Then a step can also differ because it was seen at another moment.

To look at it by hand: `npm ci && node build.mjs && node server.mjs 8123` in this folder.
