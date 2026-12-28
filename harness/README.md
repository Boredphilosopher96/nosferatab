# Rendering harness

Does a browser render like Chromium, and is it faster and smaller? Needs Node 22+, no npm dependencies; `bench` also needs a
C compiler.

```sh
cd harness
node runner/bin/harness.mjs run --browser ../path/to/nosferatab      # compare with the references
node runner/bin/harness.mjs run --browser ... --filter 04-flex       # only some cases
node runner/bin/harness.mjs run --browser ... --require geometry     # only some checks
node runner/bin/harness.mjs bench --browser ../path/to/nosferatab    # speed and memory next to Chromium
```

`--help` lists every option. [CONTRACT.md](CONTRACT.md) says what a browser has to provide.

## Fixtures

`fixtures/` goes from single boxes to whole pages; the folder number is the order to bring an engine up in. `01-boxes`
needs no text. Then the Ahem font, whose glyphs are solid squares, gets line layout right before real glyphs matter.

A tag asks for more captures: `<meta name="harness" content="viewport=1280x800,390x844; dpr=1,2">`. Default: one capture,
800x600, device pixel ratio 1. `scheme=light,dark` and `media=screen,print` add dark and printed captures. `bench-only`
leaves a fixture out of comparisons.

For input such as clicks or typing, a fixture lists steps as JSON in `<script type="application/json" id="harness-steps">`;
[lib/drive.mjs](runner/lib/drive.mjs) lists the step types. Both browsers are driven over the Chrome DevTools Protocol, so
these cases test that path too. Give `caret-color: transparent` to fields that keep focus: a caret blinks.

A fixture must render the same every time: no network, no clock, no randomness. Text uses the bundled fonts, except in
`11-fonts/system`, `11-fonts/fallback-scripts` and the default controls in `10-forms`. Chromium itself renders these two
ways depending on timing, so avoid them:

- A script that reads or scrolls laid-out text before its font loads. Await `document.fonts.load()` first.
- A background color behind a rounded, opaque image. Chromium skips the background only if the image was decoded before
  paint, which changes the edge pixels.

`14-frameworks` holds pages built with Bootstrap 5.3.9, Tailwind 4.3.5, MUI 9.6.0 and Ant Design 6.7.5 with React 19.3.1,
and Svelte 5.63.0, committed as built. All may be redistributed; [LICENSES.txt](fixtures/14-frameworks/LICENSES.txt) names
each package, version and license. Pages drawn by a script keep `reftest-wait` until drawn.

## Results

`run` writes to `harness/out`: `report.json` for programs, `summary.md` for CI, `index.html` with images side by side.

Each case has three checks. Read them in this order; each can cause the next to fail:

1. **geometry**: elements whose boxes are wrong. `own: true` marks an element wrong by itself, not just moved with its
   parent.
2. **pixels**: how many differ, where, and on which elements.
3. **styles**: properties whose computed value is wrong. Layout-dependent values such as `width` on elements with wrong
   geometry aren't counted wrong, but the check doesn't pass until they match.

Defaults allow no differing pixel and 1/64 px of geometry error, Chromium's layout precision. `--tolerance-*` loosens that.
Numbers inside `oklab()`, `lch()` and similar may differ by 0.000002, since their last digits depend on the processor.

Exit code 0: every case matches. 1: one doesn't. 2: the harness couldn't run. With `--expectations FILE`, only a
regression exits 1: a check the file lists for a case that no longer passes. `--update-expectations` rewrites the file
with what passes now.

## Wrong without saying so

A browser can list in `report.json` what it doesn't support. A case that differs from Chromium although the browser called
it exact, or named no gap that could explain it, is worse than other mismatches: an agent would trust a wrong page. `run`
lists these separately. A gap also reported in three or more matching cases counts as a false alarm and explains nothing.

## Holding ground

CI compares every pull request that touches the browser with Chromium on Linux, and fails if a check listed in
[expected/linux-x64.json](expected/linux-x64.json) stops matching. When more checks match, record them in the same pull
request:

```sh
node harness/runner/bin/harness.mjs refs                     # once, and after fixtures change
node harness/runner/bin/harness.mjs run --browser out/nosferatab --tolerance-channel 2 \
  --expectations harness/expected/linux-x64.json --update-expectations
```

Removing a check needs a reason in the pull request. [RESULTS.md](RESULTS.md) has totals over time.

## References

`refs/macos-15-arm64` holds the committed references, made on GitHub's `macos-15` Apple silicon runner with the Chromium
that `chromium.json` pins. They come from full Chrome for Testing, not `chrome-headless-shell`: the two differ on the
default monospace font, and full Chrome is what people see.

Chromium draws text differently on each macOS version; boxes stay the same. On another macOS version, make a local set
once with `node runner/bin/harness.mjs refs`. It goes to `refs/macos-<version>-arm64` and `run` uses it; until then `run`
compares with the committed set and warns. `refs/linux-x64` is for Linux. Git ignores both; remake them when `run` says
they are stale. On Linux the harness overrides system font hinting, which differs between distributions.

A device pixel ratio of 2 is emulated in a 1x browser, as Playwright does for `deviceScaleFactor`: layout stays in CSS px
and only the picture scales. A browser started with `--force-device-scale-factor=2` lays out in device px and looks
slightly different.

The manifest records the Chromium version and a hash of each fixture, its assets and the capture code; `run` refuses a
reference that no longer matches. After changing a fixture, an asset, `snapshot.js`, `chromium.mjs` or the pinned
version, regenerate:

- macOS: push, open the pull request, run `harness/runner/tools/macos-refs.sh`. GitHub makes the references on an Apple
  silicon runner and puts them in your checkout to commit. Until then the pull request's conformance check fails.
  `harness.mjs stale --platform macos-15-arm64` lists what is stale. Runners are scarce: batch fixture changes. Doesn't
  work for pull requests from forks.
- Linux, or a Mac's local set: `node runner/bin/harness.mjs refs`

Without a Mac, `harness/runner/tools/macos-compare.sh` on an open pull request's branch has GitHub build and compare it;
the report and every differing picture land in `harness/out/macos`.

A case becomes a reference only if two captures are identical and the page had no script error or failed load.

## Benchmarks

`bench` reports the median of many runs. The baseline is the pinned `chrome-headless-shell`, lighter than full Chrome and
Playwright's default for headless runs:

- **startup**: launch until ready for commands. For another browser, give the command that keeps it running and the text it
  prints when ready: `--start-command 'nosferatab serve' --ready 'listening'`.
- **time to screenshot**: launch until a complete PNG is on disk.
- **time to exit**: launch until the process has ended.
- **peak memory**: the largest total over all the browser's processes, sampled in separate runs. Physical footprint on
  macOS, proportional set size on Linux, so shared pages count once.

Hosted CI machines are noisy: use them to spot large changes, and a quiet Mac for claims.

## Checking the harness

`npm test` in `runner/` covers the library, and that no script starts a Chromium other than the pinned one
(`tools/pinned.js` starts it). `npm run self-check` runs the pinned Chromium against its own references, which must match
everywhere, then against an altered stylesheet, which must match nowhere.
