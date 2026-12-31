# Compiled scripts

Each new browser spends about 180 ms compiling an app's scripts that the last browser just threw away. This keeps the
bytecode between runs. Within one process V8 already compiles each long script once (`Known` in `native/v8/nt_v8.cc`).

## Use

```
nosferatab compile -- npx playwright test      # runs the suite as it is, and keeps its long scripts
NOSFERATAB_COMPILED=1 npx playwright test       # later runs use them
nosferatab compile --clear                      # forgets them
```

Without the variable nothing changes. Long means 16 kB or more. The exit code is the suite's. Run the whole suite: a
script's eagerly compiled functions are those of the last `compile`. Scripts are looked up by SHA-256 of their text, so
after an app change nothing needs clearing.

**What it gains.** A Playwright worker keeps its browser for all its tests, so a suite gains 180 ms once per worker: 12
tests on 4 workers went from 2.84 to 2.72 s. It pays most where browsers start often: one script per process, many short
runs, retries. Grafana's suite starts a browser for every one or two tests: 14 of its tests took 43 s of processor time
instead of 50 (3 workers, 2 runs of 14 tests against 3).

## Who makes the bytecode

V8 doesn't verify bytecode, so whoever chooses it controls the process: the file must never hold bytecode a page had a hand
in. Browsers of the suite write only notes (script text and where called functions begin); the `compile` command, which
runs no page, compiles that text in its own sandbox (one folder, no network) and seals the result. A lying note can only
make the wrong function compile early. What remains is a bug in V8's parser, which every page reaches anyway.

## The file

`compiled/scripts` in the data folder, key in `compiled/key`. Folder 0700, files 0600, single-link, opened without following
links (`native/guard`). Under 64 MB, at most 512 entries.

| Bytes | |
| --- | --- |
| 0..8 | `NTCODE1\n` |
| 8..12 | V8's tag: version, settings and processor features |
| 12..16 | number of entries |
| 16..48 | seal: HMAC-SHA256 with the key |
| 48.. | entries of 80 bytes: SHA-256 of the script, SHA-256 of the code, offset, size |
| | the code |

Little-endian. The seal covers a label, the nosferatab version, `NT_V8_BUILD`, the first 16 bytes and all entries. The key
protects from other users, damage and other builds, not from this user's programs. Anything wrong: the script compiles as
usual. Without a [sandbox](../SECURITY.md), a page that took over a browser could forge the file for the next one.

**Secrets in scripts.** A token in a large inline script ends up in the bytecode, readable by this user's programs. So
browsers with a profile or vault secrets never write notes; they do use what others compiled.

`tools/compiled-test.mjs` checks the command, a changed app, and damaged files.

## Rejected

- **Machine code ahead of time.** V8's settings for it (always-sparkplug, earlier Maglev, no flushing) gained nothing.
- **Files shared between machines.** The key, and the trust, would have to be shared.
- **Starting each test from a running, signed-in app** (copying the page with `fork()`). V8 snapshots can't hold a running
  heap, and macOS frameworks don't survive `fork`. Most of a sign-in is waiting on the server, which Playwright's
  `routeFromHAR` removes safely. Measure where the real app's boot goes before trying again.
