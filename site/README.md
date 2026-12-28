# The website

`site/build.sh` builds it into `out/site`, and `.github/workflows/pages.yml` publishes that from `main`.

- **Text is HTML** in `web/`, so it can be searched, copied and read without a script. Change it there: the pictures measure
  where the words stand and paint around them.
- **The pictures are painted by Blood**, pixel by pixel, in `src/night.blood`: the head to throw, the face with a phone and a desktop in
  its eyes, the broken block and its line, the race, and the coffin. `web/pictures.js` gives each its canvas and memory, turns
  pointer and scrolling into motion, and paints only what is on screen, 24 times a second, or once if the visitor wants less motion.
- **The first four are one shot**: the page scrolls through `.film`, and `DIVE` to `POUR` in `web/pictures.js` say at which screen the
  camera goes where. Low windows and visitors who want less motion get them one under the other. `web/plain.css` is for no scripts.
- **The slider, the tabs and the copy button are Blood too**, in `src/main.blood`. The components in `src/ui` come from [blood-ui](https://github.com/withden/blood-ui) with our colors,
  and `web/host` is Blood's own browser host from there. Both are MIT; `web/host/LICENSE-blood-ui.txt` has the texts.
- **The compared pages are real**: `node site/pictures.mjs --browser out/nosferatab` makes both and prints how many pixels differ.
- **The race's figures** stand in `web/index.html` and come from [docs/performance.md](../docs/performance.md#figures-in-the-readme).
  Change them together. The CI suite runs at its real pace, `LONG` in `web/pictures.js`; the others take as long on screen.
