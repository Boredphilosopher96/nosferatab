# The loop of an agent that builds a web app

Times what people and agents do with Playwright, in the pinned Chromium and in ours, and says whose time it is.

    node harness/perf/loop/measure.mjs --browser out/nosferatab [--only regression,plain,passing,ci,memory,dev,recordings,compare] [--runs 3] [--json FILE]
    node harness/perf/loop/measure.mjs --browser out/nosferatab --only dev --names chromium,ours,lightpanda

Build the program with `tools/build.sh` first. The first run installs the packages of this folder.
It also gets the ffmpeg that Playwright needs for videos, unless PLAYWRIGHT_BROWSERS_PATH names a folder that has it.
Close other programs. It needs 4 cores.

- **regression**: an app was deployed again. Takes pictures of the version before, compares them with the new one,
  then runs the whole suite with one worker and records a video of every test.
- **plain**: the suite with 1 worker and no videos or traces. A page that isn't recorded can skip waits.
- **passing** and **ci**: the suite with 4 workers, and traces, pictures and videos of failures. In **ci** two more tests
  fail twice, each time after a wait of a second. The rows of
  the last lane say what the worker did that was ready last, since the run takes as long as that.
- **memory**: the most memory that the suite needs with 1, 4 and 8 workers (proportional set size on Linux,
  phys_footprint on macOS).
- **dev**: a Vite server, a source file changes, the page follows, a quick check and a picture. Then a new browser for each look.
- **recordings**: a recording of every test, by Playwright and by the browser itself.
- **compare**: `nosferatab compare` on five pages of the two versions.

`app/` is a React app with a sign-in, a table, a form, dialogs and charts. `server.mjs` serves it over HTTPS with
HTTP/2, 10 ms of delay each way and 12 ms of work for each answer. `VITE_RELEASE=b` builds a version with two changes.

All of it, on a quiet Mac or Linux machine, in about 12 minutes after the build:

    tools/build.sh "$PWD/out/nosferatab"
    node harness/perf/loop/measure.mjs --browser out/nosferatab --names chromium,ours,lightpanda --runs 3 --json harness/out/loop.json

## Vite's share, and Playwright's

Between a saved file and what a test sees are three waits, and only the second is the browser's:

1. **Vite notices the change.** On macOS its watcher (chokidar with fsevents 2.3.3) asks the system to gather changes
   for 100 ms before it tells of them. On Linux it takes a few ms. A listener of its own on Vite's web socket measures
   this, and "Vite's file watcher, without a browser" compares it with the setting in docs/agent-surface.md.
2. **The page shows it**, from Vite's message on. The page itself tells when, with an observer.
3. **Playwright looks again**, after 20, 50, 100, 100 and 500 ms. What is there after 71 ms is seen after 170, so two
   equally fast browsers can be 100 ms apart in one run and level in the next. Rows with "until Playwright sees it" or
   "until it shows" have all three waits in them. Don't compare browsers by them.

## Memory on macOS

`node harness/perf/loop/memory-mac.mjs OUT ours=out/nosferatab chromium=PATH` does the
development steps with `footprint` after each, and leaves `vmmap -summary` of the main moments in OUT.

## Whose time

A regression run has one worker, so at each moment it waits for one thing. `watch.cjs` notes when Playwright's processes
had nothing to do, `who.c` samples whether a thread of the browser runs, and the server lists when it had a request.
The time of a wait is the browser's if it ran, else the network's if a request was under way, else nobody's: timers of
the app, animations, and Playwright's own pauses. What is left is Playwright and Node. The app's own scripts are part
of the browser's time. `SCRIPTS=FILE` in the environment of the suite notes how long they took.

`node harness/perf/loop/close.mjs BROWSER` times how long a browser takes to end, for which Playwright waits after the last
test of each worker.
