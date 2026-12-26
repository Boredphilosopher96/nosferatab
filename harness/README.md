# Rendering harness

Answers two questions about a browser: does it render like Chromium, and is it faster and smaller than Chromium?

It needs Node 22 or later and has no npm dependencies. `bench` also needs a C compiler.

```sh
cd harness
node runner/bin/harness.mjs run --browser ../path/to/nosferatab      # compare with the references
node runner/bin/harness.mjs run --browser ... --filter 04-flex       # only some cases
node runner/bin/harness.mjs run --browser ... --require geometry     # only some checks
node runner/bin/harness.mjs bench --browser ../path/to/nosferatab    # speed and memory next to Chromium
```

`node runner/bin/harness.mjs --help` lists every option. [CONTRACT.md](CONTRACT.md) says what a browser has to provide.

## Fixtures

`fixtures/` goes from single boxes to whole pages. The number in front of a folder is its place in that order, so an engine
can be brought up from the top down. Start with `01-boxes`, which needs no text at all, then use the Ahem font, whose glyphs
are solid squares, to get line layout right before real glyphs matter.

A fixture can ask for several captures with a tag such as
`<meta name="harness" content="viewport=1280x800,390x844; dpr=1,2">`. The default is one capture at 800x600 and a device
pixel ratio of 1. `bench-only` leaves a fixture out of comparisons.

`scheme=light,dark` and `media=screen,print` add captures with a dark color scheme or as printed. For input, such as a click
or typing, a fixture lists its steps as JSON in `<script type="application/json" id="harness-steps">`;
[lib/drive.mjs](runner/lib/drive.mjs) says which there are. These cases go through the Chrome DevTools Protocol, in Chromium
and in the browser under test alike, so they also test that way of driving it. Give `caret-color: transparent` to fields
that keep the focus, because a caret blinks.

A fixture must render the same way every time: no network, no clock, no random numbers. Text uses the bundled fonts, except
in `11-fonts/system`, `11-fonts/fallback-scripts` and the default controls in `10-forms`. Two things to avoid, because Chromium
itself renders them in one of two ways depending on timing:

- A script that reads or scrolls laid-out text before its font has loaded. Wait for `document.fonts.load()` first.
- A background color behind a rounded, opaque image. Chromium skips the background only if the image was already decoded
  when it painted, which changes the pixels along the edge.

`14-frameworks` has pages built with real libraries: Bootstrap 5.3.9, Tailwind 4.3.5, MUI 9.6.0 and Ant Design 6.7.5 with
React 19.3.1, and Svelte 5.63.0. Their code is committed as built, so nothing is fetched. All of it may be redistributed;
[LICENSES.txt](fixtures/14-frameworks/LICENSES.txt) names each package with its version and license. The pages use the
bundled fonts, and those drawn by a script keep `reftest-wait` until they are drawn.

## Results

`run` writes to `harness/out`: `report.json` for programs, `summary.md` for CI, and `index.html` with the images side by side.

Each case has three checks. Look at them in this order, because each one can cause the next to fail:

1. **geometry**: elements whose boxes are wrong. `own: true` marks an element that is wrong itself, and not only moved
   along with its parent.
2. **pixels**: how many differ, where, and which elements they fall on.
3. **styles**: properties whose computed value is wrong. Layout-dependent values such as `width` on elements with
   wrong geometry are not counted as wrong, but the check doesn't pass until they match.

The defaults allow no differing pixel and a geometry error of 1/64 px, which is one unit of Chromium's layout precision.
The `--tolerance-*` options loosen that. Numbers inside `oklab()`, `lch()` and similar colors may differ by 0.000002, because
their last digits depend on the processor.

The exit code is 0 when every case matches, 1 when one doesn't, and 2 when the harness couldn't run. With
`--expectations FILE`, only a regression gives exit code 1: a check that the file lists for a case and that no longer
passes. `--update-expectations` rewrites the file with what passes now.

## Wrong without saying so

A browser can say in `report.json` what it doesn't support. A case that differs from Chromium although the browser called its
result exact, or named no gap that could be the cause, is worse than other mismatches, because an agent then trusts a wrong
page. `run` lists these cases separately. A gap that is also reported in three or more matching cases counts as a false alarm
and doesn't explain anything.

## Holding ground

CI compares every pull request that touches the browser with Chromium on Linux, and fails if a check listed in
[expected/linux-x64.json](expected/linux-x64.json) stops matching. When a pull request makes more checks match, record them
in the same pull request:

```sh
node harness/runner/bin/harness.mjs refs                     # once, and after fixtures change
node harness/runner/bin/harness.mjs run --browser out/nosferatab --tolerance-channel 2 \
  --expectations harness/expected/linux-x64.json --update-expectations
```

Removing a check from that file needs a reason in the pull request. [RESULTS.md](RESULTS.md) shows the totals over time.

## References

`refs/macos-15-arm64` holds the committed references. They are made on GitHub's `macos-15` Apple silicon runner with the
Chromium that `chromium.json` pins. The full Chrome for Testing build makes them, not `chrome-headless-shell`, because the
two differ where a page uses the default monospace font, and full Chrome is what people see.

Chromium draws text differently on each macOS version, though boxes stay the same. On a Mac with another version, make its
own set once with `node runner/bin/harness.mjs refs`. It goes to `refs/macos-<version>-arm64`, and `run` then uses it. Until
then `run` compares with the committed set and warns. `refs/linux-x64` is for working on Linux. Git ignores both, so make them
again when `run` says they are out of date. On Linux the harness overrides the system's font hinting, which
differs between distributions.

A device pixel ratio of 2 is emulated in a browser that runs at 1x, as Playwright does for `deviceScaleFactor`. Layout then
works in CSS px and only the picture is scaled. A browser started with `--force-device-scale-factor=2` lays out in device px
instead, and its pages look slightly different.

The manifest records the Chromium version and a hash of each fixture with its assets and the capture code, and `run` refuses a reference that no
longer matches. After changing a fixture, an asset, `snapshot.js`, `chromium.mjs` or the pinned version, regenerate:

- macOS: commit and push the change, open the pull request, and run `harness/runner/tools/macos-refs.sh`. It has GitHub make
  the references on an Apple silicon runner and puts them into your checkout for you to commit. Until then the conformance
  check of the pull request fails. `harness.mjs stale --platform macos-15-arm64` lists what is out of date. The runners are
  scarce, so change several fixtures at once. It doesn't work for pull requests from forks.
- Linux, or a Mac's own set: `node runner/bin/harness.mjs refs`

To see how our browser does on a Mac without having one, run `harness/runner/tools/macos-compare.sh` on the branch of an open pull
request. GitHub builds and compares it there, and the report and every picture that differs come into `harness/out/macos`.

A case becomes a reference only if two captures of it are identical and the page had no script error or failed load.

## Benchmarks

`bench` runs each page many times and reports the median. The baseline is the pinned `chrome-headless-shell`, which is
lighter than full Chrome and what Playwright uses by default for headless runs:

- **startup**: from launch until the browser is ready for commands. For another browser, give the command that keeps it running
  and the text it prints when it is ready: `--start-command 'nosferatab serve' --ready 'listening'`.
- **time to screenshot**: from launch until a complete PNG is on disk.
- **time to exit**: from launch until the process has ended.
- **peak memory**: the largest total over all of the browser's processes, sampled continuously in separate runs.
  This is the physical footprint on macOS and the proportional set size on Linux, so shared pages aren't counted twice.

Hosted CI machines are shared and noisy. Use their numbers to spot large changes, and a quiet Mac for claims.

## Checking the harness

`npm test` in `runner/` covers the library, and that no script starts another Chromium than the pinned one (`tools/pinned.js` starts it). `npm run self-check` runs the pinned Chromium against its own references, which must
match everywhere, and then against an altered stylesheet, which must match nowhere.
