# Which tests can a change affect?

You change one line of a React app and run its 300 Playwright tests. Most of them never come near that line, so they do again
what they did a minute ago. Which ones could be left out, and how would you know that you left out the right ones?

**The state of this: it watches and skips nothing.** Every test runs. After the run you read what would have been skipped, and a
test that failed although it would have been skipped is an alarm.

## Use it

You need the folder [`tools/affected`](../tools/affected), git, a `baseURL` in the Playwright config, and a build with source maps.
With a development server such as Vite's every test always runs, because its scripts aren't the same from one start to the next.

```js
// playwright.config.js
reporter: [['list'], ['./affected/reporter.mjs', { program: '/path/to/nosferatab' }]],
```

```js
// the file that your tests take `test` from
import { test as base } from '@playwright/test'
import { watched } from './affected/affected.mjs'
export const test = watched(base)
```

Put your own fixtures on top with `watched(base).extend({ … })`, so that the notes begin before they use the page.

The first run takes the notes. Each later one ends with something like this:

    Affected tests, only watching: 17 of 27 tests would have been skipped, 11.2 s of 19.4 s.
      9 would run: the function at src/Orders.jsx:41 changed
      1 would run: it can't be followed: a second page

| Option | What it is for |
|---|---|
| `program` | Nosferatab, which decides. Otherwise `NOSFERATAB` in the environment, or `nosferatab` in the `PATH` |
| `root` | The folder whose files count, if it isn't the one with the config. Name the folder of the server too |
| `version` | Any text that stands for what isn't in the folder, such as the version of the server you test against |
| `build` | The folder with the built files. webpack puts the names of late scripts together, so nothing finds them otherwise |
| `pages`, `leaveOut` | More addresses to read, and folders that tests write into |
| `notes`, `report` | Where the notes are kept, `node_modules/.cache/nosferatab/affected.json` if you don't say, and a JSON file about each run |

## When is a skip safe?

A test is a chain of looks, each deciding the next. So:

> A test may be skipped if every look of its last real run was noted with a fingerprint of what it saw at that moment, and all
> of them are the same now.

Files are too coarse (a bundle is one file, so 82% of tests ran after any change), lines add little. Functions, mapped back
through source maps, run about half. The model checker in [`decide_tests.blood`](../agent/affected/decide_tests.blood) tries
every order of edits, looks and questions in a world of three files against the shipped code and finds no wrong skip. It does
find one for each shortcut: noting only what was found, comparing with the last commit instead of the last run, taking
fingerprints at the end, or noting only what ran and not what was looked at to get there. The decision has no `needs`, so it
can't reach a clock, file or random number.

## What is a look?

Whatever isn't understood finely counts coarsely, which only runs more tests.

| What changed | Which tests run |
|---|---|
| The inside of a function | Those that ran it. The source map leads from what V8 ran to the source, so code that the builder moved into another function counts with that one |
| Code outside of functions, or the head of one inside it | All. Builders copy constants from one source into others |
| A source that a server, a config or a test reads as well | All, and the same for what it imports |
| A spec file | Its own tests |
| A style, a script without a source map, or any other file, also a new or a deleted one, the lockfile and `.env` files that git ignores | All |
| The page itself | Those that opened that address |
| The browser, its settings, Playwright or Node | All |
| Anything that a test before it saw, if it starts from there, such as a sign-in or a serial group | Those that follow it |

Some tests can't be followed, and always run: those that failed or needed a second try last time, that open a second page or another
browser context, that have service workers or frames of other sites, or that load scripts from other servers. All tests run if the
build is older than the sources, or if a file changed while they ran.

## What can nobody see from here?

These could make a skip wrong. That is why this only watches for now:

- **A server that isn't in the folder**, and its data. Name its version in `version`.
- **Time and chance.** A test that depends on the date or on luck isn't a repetition, but looks like one.
- **Settings of a build that come from the environment** and not from a file.
- **A browser that a test starts by itself**, and files outside of the folder that it reads.
- **A source map that is wrong.**

On a React app with 27 tests broken in 51 places, none of the 33 failing changes would have been skipped; a median 10 of 27
tests would have run, and notes cost about 8% of the suite. Before anything is skipped for real, the alarms must stay silent on
your own app for a while, and the full suite still runs before a merge.

The notes stay on your computer and hold names and fingerprints, no contents. Never take them from a pull request: whoever
writes them decides what is skipped.
