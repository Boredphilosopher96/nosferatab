# Web platform tests

**How do we find what is missing before a page does?** Browsers share a large set of tests, the
[web platform tests](https://github.com/web-platform-tests/wpt). They cover far more than our own fixtures, and Chromium runs
them too. So this runner asks one question of each test: Chromium passes it, do we?

```sh
cd harness/wpt
node bin/wpt.mjs fetch                                      # 110 MB, once. It is never copied into this repository
node bin/wpt.mjs run --chromium dom/nodes                   # what the pinned Chromium passes on this machine
node bin/wpt.mjs run --browser ../../out/nosferatab dom/nodes
node bin/wpt.mjs table                                      # by area
node bin/wpt.mjs failures dom/nodes --verbose               # what Chromium passes and we don't, with messages
```

One test: `run --browser ../../out/nosferatab /dom/nodes/Node-cloneNode.html --verbose`. Results go to `harness/out/wpt` and add up
over runs, so repeat only what you changed. The tests need Python 3 for their server, and their host names in
`/etc/hosts`; the runner prints the command for that.

## How it works

- **One driver for both browsers.** Tests are opened over the debugging pipe, the way Playwright does it. `inject/` replaces
  the two files that WPT leaves to each browser: one sends results, the other turns `test_driver.click()` and its
  relatives into real input.
- **A Nosferatab per test.** It starts in milliseconds, and a crash is then one test's. Chromium keeps its page, and what doesn't
  pass there gets a second try in a new one.
- **Limits.** 5 s for an ordinary test, 15 s for one marked long, 1 GB of memory (Linux). What a stopped page had reported counts.
- **Pictures.** A reftest compares two pages in the same browser: the test, and a simpler page that must look alike. It says
  nothing about pixels in Chromium. The fixtures do that.
- **Tests that need HTTPS** (`.https.` in their name) run only with `--https`, from `http://localhost`, which browsers trust as much.
  With `--tls` they come over HTTPS from the host that the tests expect. Those that embed other sites, such as most of
  `cookies/samesite`, and those that run inside of service workers only work like that.
- **Left out:** tests over HTTP/2, manual tests.

## Holding ground

[expected.json](expected.json) lists how many checks of each file must pass. `check` runs these files, runs what fails up to two
more times, and exits with 1 when one still falls short. After a change that makes more tests pass:

```sh
node bin/wpt.mjs run --browser ../../out/nosferatab css/css-grid && node bin/wpt.mjs expect
```

CI does `check --every 8` for each pull request: an eighth of the files, always the same ones, spread over all folders. That
takes under two minutes on four cores, and all of them take about twelve. Tests that need a second or more aren't listed. On a new machine,
`./prepare.sh` downloads the tests and adds their host names.

What passes over HTTPS is in [expected-tls.json](expected-tls.json). `check --tls` and `expect --tls` use it, and CI runs a
quarter of it, 400 files in half a minute.

`expect` only raises numbers. Lowering one by hand needs a reason in the pull request.
