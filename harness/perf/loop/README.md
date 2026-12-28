# The loop of an agent that builds a web app

Times what people and agents do with Playwright, in the pinned Chromium and in ours, and says whose time it is.

    node harness/perf/loop/measure.mjs --browser out/nosferatab [--only regression,plain,passing,ci,memory,dev,recordings,compare] [--runs 3] [--json FILE]
    node harness/perf/loop/measure.mjs --browser out/nosferatab --only dev --names chromium,ours,lightpanda

Build with `tools/build.sh` first. The first run installs this folder's packages and the ffmpeg Playwright needs for
videos, unless PLAYWRIGHT_BROWSERS_PATH names a folder that has it. Needs 4 cores; close other programs.

- **regression**: an app was deployed again. Takes pictures of the version before, compares them with the new one,
  then runs the whole suite with one worker and records a video of every test.
- **plain**: the suite with 1 worker and no videos or traces. A page that isn't recorded can skip waits.
- **passing** and **ci**: the suite with 4 workers, with traces, pictures and videos of failures. In **ci** two more tests
  fail twice, each after a one-second wait. The last lane's rows show what the slowest worker did, since the run takes as
  long as that.
- **memory**: the most memory that the suite needs with 1, 4 and 8 workers (proportional set size on Linux,
  phys_footprint on macOS).
- **dev**: a Vite server; a source file changes, the page follows, a quick check and a picture. Then a new browser per look.
- **recordings**: a recording of every test, by Playwright and by the browser itself.
- **compare**: `nosferatab compare` on five pages of the two versions.

`app/` is a React app with a sign-in, a table, a form, dialogs and charts. `server.mjs` serves it over HTTPS with HTTP/2,
10 ms delay each way and 12 ms of work per answer. `VITE_RELEASE=b` builds a version with two changes.

Everything, on a quiet Mac or Linux machine, about 12 minutes after the build:

    tools/build.sh "$PWD/out/nosferatab"
    node harness/perf/loop/measure.mjs --browser out/nosferatab --names chromium,ours,lightpanda --runs 3 --json harness/out/loop.json

## Vite's share, and Playwright's

Only the middle of three waits is the browser's: Vite's watcher noticing the file (100 ms on macOS, a few on Linux), the
page showing it, and Playwright polling after 20, 50, 100, 100 and 500 ms. Rows "until Playwright sees it" or "until it
shows" include all three: don't compare browsers by them.

## Memory on macOS

`node harness/perf/loop/memory-mac.mjs OUT ours=out/nosferatab chromium=PATH` does the
development steps with `footprint` after each, and leaves `vmmap -summary` of the main moments in OUT.

## Whose time

In a one-worker regression run, a wait is the browser's if a browser thread ran (`who.c`), else the network's if a request
was open, else nobody's (app timers, Playwright's pauses); the rest is Playwright and Node. `SCRIPTS=FILE` records the app's
script time. `node harness/perf/loop/close.mjs BROWSER` times a browser's exit, which Playwright waits for per worker.
