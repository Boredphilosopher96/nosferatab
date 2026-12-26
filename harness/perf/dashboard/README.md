# A heavy dashboard

**Does the browser hold up on a real analytics app?** Small pages don't answer that. This app has what makes such apps heavy:

| Part | Made with |
|---|---|
| 100,000 rows as 24 MB of JSON, kept in one store that most of the page follows | zustand |
| A virtual table with sorting, selection and a sticky header | TanStack Table and Virtual |
| A grid with a pinned column | AG Grid |
| Canvas charts with tooltips, legends and a heat map | ECharts, Chart.js, uPlot, and sparklines by hand |
| Filters, date ranges, search and a dark theme that draw everything again | React 19, production build |
| Live updates that change 40 rows and add a point | fetch |
| Charts that follow their box, and charts that wait until they come near the window | ResizeObserver, IntersectionObserver |
| Sums away from the page's thread | a web worker |
| A range of dates in a calendar, a filter with a search, menus, a slider, a dialog with tabs | Radix, react-day-picker |
| SVG charts with tooltips and a brush | Recharts |
| Columns to drag wider and into another order, pinned and hidden ones | TanStack Table, dnd-kit |
| A small window and a page for the printer | media queries |

The data is made up, and the same on every run.

```sh
node harness/perf/dashboard/drive.mjs --browser out/nosferatab            # all steps, about 2 minutes
node harness/perf/dashboard/drive.mjs --browser out/nosferatab --steps analysis --rows 5000 # calendar, filters, dragging, print
node harness/perf/dashboard/drive.mjs --browser out/nosferatab --rows 5000 --only 7
node harness/perf/dashboard/drive.mjs --browser out/nosferatab --soak 100 # memory over 100 more rounds
```

The first run installs the pinned npm packages. The script uses the page as an agent would, through Playwright, in
Chromium (`chrome-headless-shell`, the lighter opponent) and in Nosferatab, and compares after each step: the picture, the box of
every element, the text of all table rows, the time until the page has settled, the time for a picture, CPU time and
memory of all processes. `harness/out/dashboard` holds the pictures, the pixels that differ (`diff-NN.png`) and `report.json`.

- `--no-worker` does the sums on the page's thread.
- `--motion` lets charts animate. Then a step can also differ because it was seen at another moment.

To look at it by hand: `npm ci && node build.mjs && node server.mjs 8123` in this folder.
