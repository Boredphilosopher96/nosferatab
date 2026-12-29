# The website

`site/build.sh` builds it into `out/site`, and `.github/workflows/pages.yml` publishes that from `main`.

- **Text is HTML** in `web/`, so it can be searched, copied and read without a script. Change it there: the pictures measure
  where the words stand and paint around them.
- **The pictures are painted by Blood**, pixel by pixel, in `src/night.blood`: the head to throw, the seesaw, the papers he reads, the
  race, six features and the coffin. `web/pictures.js` gives each its canvas and memory, turns pointer and scrolling into motion,
  and paints only what is on screen, 24 times a second, or once if the visitor wants less motion.
- **The first four are one shot**: the page scrolls through `.film`, and `FLOOD` to `POUR` in `web/pictures.js` say at which screen
  what happens. Low windows and visitors who want less motion get them one under the other. `web/plain.css` is for no scripts.
- **They are a castle in 3D** where the browser has WebGL 2 on a real graphics chip. `web/depth.js` paints solid things by one
  lamp, with its shadows and beams, dithers them to our four colors, and gets coarser on slow machines. `web/castle.js` has the four
  rooms and the game with the head. Everywhere else Blood's flat pictures of the same scenes show, so change both.
- **The stone letters** come from `web/glyphs.js`, which `site/glyphs.py` cuts from Anton. The headline may use any letter in there.
- **Papers and coffins are to scale**: the papers by their tokens, and a coffin's volume, or its area when flat, by its memory.
- **Every scene is a toy**: `touch` in `web/pictures.js` tells a scene what the pointer has taken. Coffins can be thrown, papers torn and pulled,
  runners set down elsewhere; the figures never change. A finger takes what it touches and scrolls everywhere else.
- **The six features are rooms** where there is 3D: `web/rooms.js`. Each opens with a bug (`q`), and the feature under it beats that bug. The head
  follows the pointer, a click makes it strike, a drag throws it, and each room's `pilot` plays for whoever only scrolls. What the browser says
  in `line` is worded as its real answers are.
- **The game** is a package of its own, `game/`, and loads only when somebody presses "play". Blood does all of it: `sim.blood` has the rules, foes and
  waves, `paint.blood` paints each picture of 480 by 300 cells with the head as its lamp, `sound.blood` makes every sound and the music when it starts. `web/game.js` hands over
  keys, thumbs and the pointer, and puts score, hints and the choice of tools on top as HTML. A tool in the game is a real tool of the browser, so
  change `TOOLS` there with it. `#beat=17200` behind the address is a dare. `pictures/game.png` is a picture from it.
  `node site/check-game.mjs` plays with real clicks and keys against the served `out/site`. Run it after every change to the page's pointer or the game's keys.
- **A feature** is an item of `.gallery` in `web/index.html`; `data-art` names its room and its flat picture. A new picture needs a name in `ART`, a
  function in `gallery` and its ground in both `night.blood` and `site.css`.
- **The page ends in the hall it began in**, with other words (`finale` in `web/pictures.js`). Copying the commands puts the lights out. Without 3D a coffin holds them.
- **The slider and the copy button are Blood too**, in `src/main.blood`. The components in `src/ui` come from [blood-ui](https://github.com/withden/blood-ui) with our colors,
  and `web/host` is Blood's own browser host from there. Both are MIT; `web/host/LICENSE-blood-ui.txt` has the texts.
- **The film** is `web/film.mp4`, its still `web/film.png`, and `web/pictures/share.png` is the page's first screen at 1920 by 1008, for shared links. All
  three keep their names, because the release page links them. The page loads the film when somebody plays it. For a new one:
  `ffmpeg -i NEW -c:v libx264 -preset slower -tune animation -crf 27 -pix_fmt yuv420p -c:a aac -b:a 128k -movflags +faststart site/web/film.mp4`
- **The compared pages are real**: `node site/pictures.mjs --browser out/nosferatab` makes both and prints how many pixels differ.
- **The figures** stand in `web/index.html` and nowhere else, the three main ones twice (`.proof` on the first screen, and their scenes): bars, papers, coffins and the pace of the race are read from there,
  and `data-tokens` splits the two sums of the context scene by task. They come from
  [docs/performance.md](../docs/performance.md#figures-in-the-readme) and [docs/agent-surface.md](../docs/agent-surface.md#what-it-costs-an-agent).
