# The website

`site/build.sh` builds it into `out/site`, and `.github/workflows/pages.yml` publishes that from `main`.

- **Text is HTML** in `web/`, so it can be searched, copied and read without a script. Change it there: the pictures measure
  where the words stand and paint around them.
- **The pictures are painted by Blood**, pixel by pixel, in `src/night.blood`: the wall behind the headline, the vampire that traces a
  broken block to its line, the face with a phone and a desktop in its eyes, the race up the stairs, and the coffin.
  `web/pictures.js` gives each its canvas and memory, turns the pointer into motion, and paints only what is on screen,
  24 times a second, or once if the visitor wants less motion.
- **The slider and the copy button are Blood too**, in `src/main.blood`. The components in `src/ui` come from [blood-ui](https://github.com/withden/blood-ui) with our colors,
  and `web/host` is Blood's own browser host from there. Both are MIT; `web/host/LICENSE-blood-ui.txt` has the texts.
- **The compared pages are real**: `node site/pictures.mjs --browser out/nosferatab` makes both and prints how many pixels differ.
- The race runs at the measured pace, 3.18 s against 6.37 s: `OURS` and `THEIRS` in `web/pictures.js`, from
  [docs/performance.md](../docs/performance.md#figures-in-the-readme). Change them together.
