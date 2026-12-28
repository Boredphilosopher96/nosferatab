# Rendering harness

Does a browser render like Chromium, and is it faster and smaller? Needs Node 22+, no npm dependencies; `bench` also needs a
C compiler. `--help` lists every option; [CONTRACT.md](CONTRACT.md) says what a browser must provide.

```sh
cd harness
node runner/bin/harness.mjs run --browser ../path/to/nosferatab      # compare with the references
node runner/bin/harness.mjs run --browser ... --filter 04-flex       # only some cases
node runner/bin/harness.mjs run --browser ... --require geometry     # only some checks
node runner/bin/harness.mjs bench --browser ../path/to/nosferatab    # startup, time to screenshot, peak memory
```

## Fixtures

`fixtures/` goes from single boxes to whole pages; the folder number is the order to bring an engine up in.

- More captures: `<meta name="harness" content="viewport=1280x800,390x844; dpr=1,2">`, also `scheme=light,dark` and
  `media=screen,print`. Default: one capture, 800x600, ratio 1. `bench-only` leaves a fixture out of comparisons.
- Input: JSON steps in `<script type="application/json" id="harness-steps">`; [lib/drive.mjs](runner/lib/drive.mjs) lists
  the step types. Give fields that keep focus `caret-color: transparent`.
- A fixture must render the same every time: no network, clock or randomness, bundled fonts only (except
  `11-fonts/system`, `11-fonts/fallback-scripts` and default controls in `10-forms`).
- Chromium itself renders two ways depending on timing, so avoid: scripts that read laid-out text before its font loads
  (await `document.fonts.load()`), and a background behind a rounded opaque image.
- `14-frameworks` holds built pages from Bootstrap, Tailwind, MUI, Ant Design with React, and Svelte, with their licenses
  in [LICENSES.txt](fixtures/14-frameworks/LICENSES.txt).

## Results

`run` writes `harness/out`: `report.json`, `summary.md` for CI, `index.html` with pictures side by side. Each case has three
checks; fix them in this order, since each can cause the next to fail:

1. **geometry**: wrong boxes. `own: true` marks an element wrong by itself, not just moved with its parent.
2. **pixels**: how many differ, where, on which elements.
3. **styles**: wrong computed values.

Defaults allow no differing pixel and 1/64 px of geometry. Exit 0: all match; 1: one doesn't (with `--expectations FILE`,
only a regression); 2: the harness couldn't run.

**Wrong without saying so.** A case that differs although the browser reported no gap that could explain it is listed
separately: an agent would trust a wrong page.

## Holding ground

CI fails when a check listed in [expected/linux-x64.json](expected/linux-x64.json) stops matching. When more match, record
them in the same pull request:

```sh
node harness/runner/bin/harness.mjs refs                     # once, and after fixtures change
node harness/runner/bin/harness.mjs run --browser out/nosferatab --tolerance-channel 2 \
  --expectations harness/expected/linux-x64.json --update-expectations
```

Removing a check needs a reason in the pull request. [RESULTS.md](RESULTS.md) has totals over time.

## References

`refs/macos-15-arm64` is committed, made on GitHub's Apple silicon runner with full Chrome for Testing at the version
`chromium.json` pins. Chromium draws text differently on each macOS version, so on another one `refs` makes a local set
(`refs/macos-<version>-arm64`); `refs/linux-x64` is for Linux. Git ignores both.

A reference records a hash of its fixture, assets and capture code, and `run` refuses a stale one. After changing a
fixture, an asset, `snapshot.js`, `chromium.mjs` or the pin:

- macOS: open the pull request, run `harness/runner/tools/macos-refs.sh`; GitHub makes the references and puts them in your
  checkout to commit. Runners are scarce: batch fixture changes. Not for forks.
- Linux, or a Mac's local set: `node runner/bin/harness.mjs refs`.

Without a Mac, `harness/runner/tools/macos-compare.sh` has GitHub build and compare a pull request's branch into
`harness/out/macos`. A ratio of 2 is emulated as Playwright's `deviceScaleFactor` does: layout in CSS px, picture scaled.

## Checking the harness

`npm test` in `runner/` covers the library and that nothing starts a Chromium other than the pinned one. `npm run
self-check` runs the pinned Chromium against its own references (must match everywhere), then against an altered sheet
(must match nowhere).
