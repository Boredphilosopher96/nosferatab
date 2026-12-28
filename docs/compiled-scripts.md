# Compiled scripts

A test suite opens the same app again and again, and each new browser spends a third of a second compiling what the last
one just threw away. This keeps the bytecode between runs.

V8 compiles in two steps: the whole script's top level at once, other functions when first called. For the 3.5 MB of
`harness/perf/dashboard` that is 100 ms, then about 80 ms. Within a process V8 compiles each long script once (`Known` in
`native/v8/nt_v8.cc`); a new process, or a new thread of pages, starts from nothing.

## Use

```
nosferatab compile -- npx playwright test      # runs the suite as it is, and keeps its long scripts
NOSFERATAB_COMPILED=1 npx playwright test       # later runs use them
nosferatab compile --clear                      # forgets them
```

Without the variable nothing changes. Long means 16 kB or more. The exit code is the suite's. Run the whole suite: a
script's functions are those of the last `compile`. After an app change nothing needs clearing: scripts are looked up by
SHA-256 of their text, so changed chunks compile as usual and the rest still match.

## Who makes the bytecode

V8 doesn't verify bytecode, so whoever chooses it controls the process: the file must never hold bytecode a page had a
hand in. Letting the browser that ran the suite write its bytecode fails that: a page that took over that browser would own
every later one.

```
 browsers of the suite            the compile command              later browsers
 (run pages, sandboxed)           (runs no script)

 text of long scripts    note     compiles the text with           look up SHA-256
 + where the functions  ------->  these functions, in its  ----->  of the text, check
   begin that ran         JSON    own sandbox, seals       pack    the code, run it
```

Browsers write only text and positions. A lying note can make the wrong function compile early, which costs time, or add
an unused script; the bytecode is still what V8 makes from the text whose hash names it.

What remains: V8's parser reads foreign text in the compile command, the same parser every page reaches, so an attack needs
a bug in parsing alone. On macOS the command enters a sandbox before reading a note: one folder, `compiled`, and no
network. It tries to connect from inside, and compiles nothing if that isn't forbidden.

## The file

`compiled/scripts` in the data folder (`docs/sign-ins.md`), key in `compiled/key`. Folder 0700, files 0600, opened without
following links, single-link, owned by this user (`native/guard`). The sandbox closes the whole data folder to pages. Linux
has no sandbox yet, so there a page that took over a browser could read the key and forge a file for the next one, as it
could change any other file.

| Bytes | |
| --- | --- |
| 0..8 | `NTCODE1\n` |
| 8..12 | V8's tag: version, settings and processor features |
| 12..16 | number of entries, up to 512 |
| 16..48 | seal: HMAC-SHA256 with the key |
| 48.. | entries of 80 bytes: SHA-256 of the script, SHA-256 of the code, offset, size |
| | the code |

Little-endian. The seal covers a label, the nosferatab version, a hash of V8's archive with all sources linked into it
(`NT_V8_BUILD`), the first 16 bytes and all entries. The key is not the vault's: every program of this user can read it, so
it protects from other users, damage and files of other builds, not from the user's own programs, which could change the
browser itself.

At start a browser opens the file, checks the seal and keeps the descriptor, all before entering its sandbox. For each long
script, the entry's code is read, checked against its SHA-256, and given to V8, which checks version, settings and source
length again. Anything wrong: the script compiles as usual. A file from another build is ignored whole.

The file stays under 64 MB; new entries go first and old ones stay until the room is used. Notes sit in a private
temporary folder and are deleted before compiling; if the command is killed, that folder, which holds the app's sources,
stays.

**Secrets in scripts.** A page can put a token in a large inline script; it is then a string in the bytecode, readable by
this user's programs until `--clear` or until pushed out. Browsers with a profile or vault secrets, `login` included, never
write notes, since sign-in pages often do this and a profile promises encryption. They do use what others compiled.

`tools/compiled-test.mjs` checks the command, a changed app, and damaged files.

## What it gains

Release build, Linux on 4 cores, 5,000 rows, Chromium 161:

| | as usual | compiled | Chromium |
| --- | --- | --- | --- |
| first load in a process | 459 ms | 275 ms | 398 to 416 ms |
| later loads in it | 184 ms | 180 ms | about 380 ms |
| Playwright suite, 12 tests, 1 worker | 4.36 s | 4.17 s | 6.56 s |
| the same, 4 workers | 2.84 s | 2.72 s | 3.69 s |

A Playwright worker keeps its browser for all its tests, so a suite gains the 180 ms once per worker. It pays most where
browsers start often: one script per process, many short runs, retries (which get a new worker). The pack is 3.7 MB for
3.5 MB of source.

## Rejected

- **Sharing bytecode between threads of one process without a file.** Each new thread loses 180 ms once, but the file
  already serves them; a second mechanism isn't worth its code.
- **Machine code ahead of time.** V8's settings for it (always-sparkplug, smaller batches, feedback from the first call, an
  earlier Maglev, no flushing) gained nothing on the dashboard, and the first costs memory.
- **Files shared between machines.** The key, and the trust, would have to be shared.
