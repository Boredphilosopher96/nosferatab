# The loop of an agent that builds a web app

Times three things people and agents do with Playwright, in the pinned Chromium and in ours, and says whose time it is.

    node harness/perf/loop/measure.mjs --browser out/nosferatab [--only regression,ci,memory,dev] [--runs 3] [--json FILE]
    node harness/perf/loop/measure.mjs --browser out/nosferatab --only dev --names chromium,ours,lightpanda

Build the program with `tools/build.sh` first. The first run installs the packages of this folder.
Playwright needs its own ffmpeg for the videos: `npx playwright install ffmpeg`.
Close other programs. It needs 4 cores and Linux, since it reads /proc.

- **regression**: an app was deployed again. Takes pictures of the version before, compares them with the new one,
  then runs the whole suite with one worker and records a video of every test.
- **ci**: the suite with 4 workers. Traces, pictures and videos of failures, and two tests that fail twice.
- **memory**: the most memory that the suite needs with 1, 4 and 8 workers (proportional set size).
- **dev**: a Vite server, a source file changes, the page follows, a quick check and a picture. Then a new browser for each look.

`app/` is a React app with a sign-in, a table, a form, dialogs and charts. `server.mjs` serves it over HTTPS with
HTTP/2, 10 ms of delay each way and 12 ms of work for each answer. `VITE_RELEASE=b` builds a version with two changes.

## Memory on macOS

`who.c` reads Linux's figures. `node harness/perf/loop/memory-mac.mjs OUT ours=out/nosferatab chromium=PATH` does the
development steps with `footprint` after each, and leaves `vmmap -summary` of the main moments in OUT.

## Whose time

A regression run has one worker, so at each moment it waits for one thing. `watch.cjs` notes when Playwright's processes
had nothing to do, `who.c` samples whether a thread of the browser runs, and the server lists when it had a request.
The time of a wait is the browser's if it ran, else the network's if a request was under way, else nobody's: timers of
the app, animations, and Playwright's own pauses. What is left is Playwright and Node. The app's own scripts are part
of the browser's time. `SCRIPTS=FILE` in the environment of the suite notes how long they took.

On Linux ours says that it runs on a Mac, and Playwright presses Control for `ControlOrMeta` there. `mac.cjs` makes it
press Meta, so that both browsers do the same work.
