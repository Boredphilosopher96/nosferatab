# Compiled scripts

Each new browser would spend 100 to 180 ms compiling an app's scripts that the last browser just threw away. So bytecode is
kept between runs. Within one process V8 already compiles each long script once (`Known` in `native/v8/nt_v8.cc`).

## Use

Nothing to do. A browser notes which long script files it ran and which of their functions were called. When the next
browser starts, a separate process of lowest priority compiles what was noted, and browsers after that take it.

```
NOSFERATAB_COMPILED=0 npx playwright test       # neither uses nor keeps anything
nosferatab compile -- npx playwright test       # compiles right after the suite, as for an image that CI starts from
nosferatab compile --clear                      # forgets everything
```

Long means 16 kB or more. Scripts are looked up by SHA-256 of their text, so after an app change nothing needs clearing.

**What is never kept by itself:** scripts inside a page, and those whose address doesn't end in a script's extension
(`.js`, `.mjs`, `.ts` and the like), since servers put tokens into them. 

**Who stays out.** Browsers with a profile, with vault secrets or with a copied login (`--state`, the tool `session`) neither
keep nor use anything, the last from the moment they get it. Cookies that a test sets itself, as with Playwright's
`storageState`, don't count as one. Browsers without a [sandbox](../SECURITY.md) keep nothing, and use something only with `NOSFERATAB_COMPILED=1`.
`nosferatab compile` also takes scripts inside pages.

**What it gains.** A Playwright worker keeps its browser for all its tests, so a suite gains 180 ms once per worker: 12
tests on 4 workers went from 2.84 to 2.72 s. It pays most where browsers start often: one script per process, many short
runs, retries. Grafana's suite starts a browser for every one or two tests: 14 of its tests took 43 s of processor time
instead of 50 (3 workers, 2 runs of 14 tests against 3).

## Who makes the bytecode

V8 doesn't verify bytecode, so whoever chooses it controls the process: the file must never hold bytecode a page had a hand
in. Browsers write only notes (script text and where called functions begin), into a file that was opened before the
sandbox closed. A process that runs no page compiles that text in its own sandbox (one folder, no network) and seals the result. A lying note can only
make the wrong function compile early. What remains is a bug in V8's parser, which every page reaches anyway. It could not reach a
browser with a login, since those take no kept code.

## What a run leaves behind

A browser without a profile forgets its pages, cookies and storage, and leaves only this, for you alone to read:

| In `compiled/` | |
| --- | --- |
| `notes/*.notes` | text of script files that were noted, until a later browser starts and has them compiled |
| `scripts` | their bytecode, at most 64 MB and 512 scripts; the oldest leave |
| `key` | what seals it |

`compiled/` is in `~/.local/share/nosferatab` on Linux (or below `XDG_DATA_HOME`), in
`~/Library/Application Support/nosferatab` on macOS, or in `NOSFERATAB_HOME`. With `NOSFERATAB_COMPILED=0` a browser leaves
nothing there, and `nosferatab compile --clear` removes what is there. `tools/check-sandbox.py` checks what is left with and without it.

## The file

`compiled/scripts` in the data folder, key in `compiled/key`. Folder 0700, files 0600, single-link, opened without following
links (`native/guard`). Under 64 MB, at most 512 entries: new ones come first, and the oldest leave.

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

**Secrets in scripts.** What a script's text holds ends up in the bytecode, readable by this user's programs. That is why
the list above leaves so much out.

**The engine's own scripts** are compiled when nosferatab is built and lie in the program, so no start compiles them.

`tools/compiled-test.mjs` checks the command, a changed app, and damaged files.

## Rejected

- **Machine code ahead of time.** V8's settings for it (always-sparkplug, earlier Maglev, no flushing) gained nothing.
- **Files shared between machines.** The key, and the trust, would have to be shared.
- **Starting each test from a running, signed-in app** (copying the page with `fork()`). V8 snapshots can't hold a running
  heap, and macOS frameworks don't survive `fork`. Most of a sign-in is waiting on the server, which Playwright's
  `routeFromHAR` removes safely. Measure where the real app's boot goes before trying again.
