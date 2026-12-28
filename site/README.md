# The website

`site/build.sh` builds it into `out/site`, and `.github/workflows/pages.yml` publishes that from `main`.

- **Text is HTML** in `web/`, so it can be searched, copied and read without a script.
- **The pictures are painted by Blood**, pixel by pixel: `src/night.blood` has the wall, the dawn and the test tubes. `web/pictures.js`
  gives each one its canvas and memory, moves the head after the pointer, and paints only what is on screen, 24 times a second,
  or once if the visitor wants less motion.
- **What can be operated is Blood too**: the tabs, the slider and the copy button, in `src/main.blood`. The components in `src/ui` come from [blood-ui](https://github.com/withden/blood-ui) with our colors,
  and `web/host` is Blood's own browser host from there. Both are MIT; `web/host/LICENSE-blood-ui.txt` has the texts.
- **The answers are the browser's own:** `diff` from `node site/pictures.mjs --browser out/nosferatab`, which breaks the example app, makes
  the pictures and prints what `index.html` quotes; `check` and `layout` from `docs/agent-surface.md`. Change them together.
- Figures come from [docs/performance.md](../docs/performance.md#figures-in-the-readme) and the README. Change them together. The
  tubes' levels are `SHARES` in `src/night.blood` and `--share` in `web/site.css`.
- When there is a release, change the hero's "Early. ... Homebrew is coming.", "Anyone who needs a stable release." and the section `#build`.
