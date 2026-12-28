# The website

`site/build.sh` builds it into `out/site`, and `.github/workflows/pages.yml` publishes that from `main`.

- **Text is HTML** in `web/`, so it can be searched, copied and read without a script.
- **What moves or can be operated is Blood** in `src/`, compiled to WebAssembly: the shadow, the chart, the tabs, the slider and
  the copy button. The components in `src/ui` come from [blood-ui](https://github.com/withden/blood-ui) with our colors,
  and `web/host` is Blood's own browser host from there. Both are MIT; `web/host/LICENSE-blood-ui.txt` has the texts.
- **The demo is recorded, not written:** `node site/pictures.mjs --browser out/nosferatab` breaks the example app and puts the answers
  into `index.html`. Run it again when `examples/app` or the answers of `diff` change.
- Figures come from [docs/performance.md](../docs/performance.md#figures-in-the-readme) and the README. Change them together. The
  chart's lengths are in `src/drips.blood`.
- When there is a release, change the hero's "No release yet" and the section `#build`.
