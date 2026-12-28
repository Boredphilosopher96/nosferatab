# The website

`site/build.sh` builds it into `out/site`, and `.github/workflows/pages.yml` publishes that from `main`.

- **Text is HTML** in `web/`, so it can be searched, copied and read without a script. Change it there: the pictures measure
  where the words stand and paint around them.
- **The pictures are painted by Blood**, pixel by pixel, in `src/night.blood`: the head to throw, the seesaw, the papers he reads, the
  race, six features and the coffin. `web/pictures.js` gives each its canvas and memory, turns pointer and scrolling into motion,
  and paints only what is on screen, 24 times a second, or once if the visitor wants less motion.
- **The first four are one shot**: the page scrolls through `.film`, and `FLOOD` to `POUR` in `web/pictures.js` say at which screen
  what happens. Low windows and visitors who want less motion get them one under the other. `web/plain.css` is for no scripts.
- **Papers and coffins are to scale**: the papers' lengths are `TOKENS`, and a coffin's area is its memory.
- **A feature** is an item of `.gallery` in `web/index.html`; `data-art` names its picture. A new picture needs a name in `ART`, a
  function in `gallery` and its ground in both `night.blood` and `site.css`.
- **The slider and the copy button are Blood too**, in `src/main.blood`. The components in `src/ui` come from [blood-ui](https://github.com/withden/blood-ui) with our colors,
  and `web/host` is Blood's own browser host from there. Both are MIT; `web/host/LICENSE-blood-ui.txt` has the texts.
- **The film** is `web/film.mp4`, its still `web/film.png`, and `web/pictures/share.png` is that still cut for shared links. All
  three keep their names, because the release page links them. The page loads the film when somebody plays it. For a new one:
  `ffmpeg -i NEW -c:v libx264 -preset slower -tune animation -crf 27 -pix_fmt yuv420p -c:a aac -b:a 128k -movflags +faststart site/web/film.mp4`
- **The compared pages are real**: `node site/pictures.mjs --browser out/nosferatab` makes both and prints how many pixels differ.
- **The figures** stand in `web/index.html` and come from [docs/performance.md](../docs/performance.md#figures-in-the-readme) and
  [docs/agent-surface.md](../docs/agent-surface.md#what-it-costs-an-agent). Change them together. The CI suite runs at its real pace,
  `LONG` and `OURS` in `web/pictures.js`, and the share of our coffin is `SHARE`.
