# Compiled scripts

## The problem

A test suite opens the same app again and again. Why does each new browser spend a third of a second on
work that the last one has just thrown away?

V8 runs bytecode, and makes it from the source in two steps. First it reads the whole script and compiles
its top level. Other functions are only skimmed, and compiled when somebody calls them. For the 3.5 MB of
the dashboard in `harness/perf/dashboard` that is 100 ms for the first step and about 80 ms for the second.
Within a process V8 gets each long script once (`Known` in `native/v8/nt_v8.cc`). A new process, and each
new thread of pages, starts from nothing.

## The command

```
nosferatab compile -- npx playwright test      # runs the suite as it is, and keeps its long scripts
NOSFERATAB_COMPILED=1 npx playwright test       # later runs use them
nosferatab compile --clear                      # forgets them
```

Without the variable nothing changes. A script counts as long from 16 kB on. The command's exit code is that
of the suite. Run the whole suite, because the functions of a script are those of the last `compile`.

Nothing has to be cleared after a change of the app: a script is looked up by SHA-256 of its text, so a
changed chunk is compiled as usual and the others still fit.

## Who makes the bytecode

V8 doesn't check bytecode. Whoever can choose it controls the process, so the file must never hold bytecode
that a page had a hand in. The obvious way, to let the browser that ran the suite write its bytecode down,
fails here: a page that took over that browser would then own every later one.

```
 browsers of the suite            the compile command              later browsers
 (run pages, sandboxed)           (runs no script)

 text of long scripts    note     compiles the text with           look up SHA-256
 + where the functions  ------->  these functions, in its  ----->  of the text, check
   begin that ran         JSON    own sandbox, seals       pack    the code, run it
```

The browsers write only text and positions. A lie in a note can make a wrong function compile early, which
costs time, or add a script that nobody asks for. The bytecode still is what V8 makes from the text whose
hash is its name.

What is left: V8's parser reads foreign text in the compile command. That is the same parser that every page
reaches, without any script that runs, so an attack would need an error in parsing alone. On macOS the
command enters a sandbox before it looks at the first byte of a note. It has one folder there, `compiled`, and
no network. It tries to connect from inside, and compiles nothing if that isn't forbidden.

## The file

`compiled/scripts` in the data folder (`docs/sign-ins.md`), with the key in `compiled/key`. Folder 0700,
files 0600, opened without following links, one name each, owned by this user (`native/guard`). Pages can't
read or write there, since the sandbox closes the whole data folder. Linux has no sandbox yet, so there a page that
took over a browser could read the key and make a file for the next one, as it could change any other file.

| Bytes | |
| --- | --- |
| 0..8 | `NTCODE1\n` |
| 8..12 | V8's tag: version, settings and features of the processor |
| 12..16 | number of entries, up to 512 |
| 16..48 | seal: HMAC-SHA256 with the key |
| 48.. | entries of 80 bytes: SHA-256 of the script, SHA-256 of the code, offset, size |
| | the code |

Numbers begin with their lowest byte. The seal covers a label, the version of nosferatab, a hash of V8's
archive with all sources it is linked with (`NT_V8_BUILD`), the first 16 bytes and all entries. The key is
not the vault's: every program of this person can read it, so it protects from other users, from damage and
from files of other builds, not from programs that the person runs. Those could change the browser itself.

At its start a browser opens the file, checks the seal and keeps the descriptor, all before it enters its
sandbox and loads a page. When a page has a long script, its entry's code is read into memory, compared with
its SHA-256, and given to V8, which checks version, settings and the length of the source again.

Whatever is wrong, the script is compiled as usual. A file for another build is ignored as a whole.

The file stays under 64 MB. New entries come first, and old ones stay behind them until the room is used up.
The notes lie in a private folder among the temporary files, and are deleted before anything is compiled. If
the command is killed, that folder stays. It holds the app's sources.

**Secrets in scripts.** A page can put a token into a large inline script. Then the token is a string in the
bytecode, readable for this user and their programs, until `--clear` or until newer entries push it out.
Browsers with a profile or with secrets from the vault, `login` among them, never note anything, because sign-in
pages do this often and a profile promises to be encrypted. They do use what others compiled.

`tools/compiled-test.mjs` checks the command, a changed app, and damaged files.

## What it gains

Release build, Linux on 4 cores, 5,000 rows, Chromium 161:

| | as usual | compiled | Chromium |
| --- | --- | --- | --- |
| first load in a process | 459 ms | 275 ms | 398 to 416 ms |
| later loads in it | 184 ms | 180 ms | about 380 ms |
| Playwright suite, 12 tests, 1 worker | 4.36 s | 4.17 s | 6.56 s |
| the same, 4 workers | 2.84 s | 2.72 s | 3.69 s |

A Playwright worker keeps its browser for all of its tests, so a suite gains the 180 ms once for each worker.
It is worth most where browsers are started often: one script per process, many short runs, retries, which
get a new worker. The pack has 3.7 MB for 3.5 MB of source.

## What was left out

- **Bytecode shared between the threads of one process, without a file.** Each new thread loses the 180 ms
  once. The file serves them too, and a second way to do the same isn't worth its code.
- **Machine code made early.** V8's settings for it (always-sparkplug, smaller batches, feedback from the
  first call, an earlier Maglev, no flushing) gained nothing on the dashboard, and the first costs memory.
- **Files shared between machines.** Then the key would have to be shared, and with it the trust.
