# The website

`site/build.sh` builds it into `out/site`, and `.github/workflows/pages.yml` publishes that from `main`.

- **Text is HTML** in `web/`, so it can be searched, copied and read without a script.
- **The pictures are painted by Blood**, pixel by pixel: `src/night.blood` has the wall, the dawn and the test tubes. `web/pictures.js`
  gives each one its canvas and memory, moves the head after the pointer, and paints only what is on screen, 24 times a second,
  or once if the visitor wants less motion.
- **What can be operated is Blood too**: the tabs, the slider and the copy button, in `src/main.blood`. The components in `src/ui` come from [blood-ui](https://github.com/withden/blood-ui) with our colors,
  and `web/host` is Blood's own browser host from there. Both are MIT; `web/host/LICENSE-blood-ui.txt` has the texts.
- **The demo is recorded, not written:** `node site/pictures.mjs --browser out/nosferatab` breaks the example app and puts the answers
  into `index.html`. Run it again when `examples/app` or the answers of `diff` change.
- Figures come from [docs/performance.md](../docs/performance.md#figures-in-the-readme) and the README. Change them together. The
  tubes' levels are `SHARES` in `src/night.blood` and `--share` in `web/site.css`.
- When there is a release, change the hero's "Not released yet", "you need a stable release" and the section `#build`.
