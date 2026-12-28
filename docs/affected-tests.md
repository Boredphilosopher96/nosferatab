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

## How do you know that a test would only repeat itself?

The first idea is to ask which files a test loads. A builder joins an app into a few files, so every test loads nearly all of
them, and nearly every test runs after nearly every change.

The second idea is to ask which *functions* ran. V8 counts that by itself. But a test isn't made of functions alone. It fails when
a style hides its button, when the server answers differently, or when a file appears where there was none.

So take a step back. A test is a chain of looks. It looks at something, and what it sees decides where it looks next. If every
look would show the same again, the first one shows the same, so the second look is at the same thing, and so on to the end. Then
the verdict is the same too. That gives the rule:

> A test may be skipped if every look of its last real run was noted with a fingerprint of what it saw at that moment, and all
> of them are the same now.

```mermaid
flowchart LR
  P["The test runs in the browser"] -->|"functions that ran, pages, styles"| N["Notes of this test"]
  F["Files, and what the server<br/>hands out before the run"] -->|fingerprints| D{"nosferatab affected<br/>all the same?"}
  N --> D
  D -->|yes| S["would only repeat itself"]
  D -->|"no, or not known"| R["has to run, and why"]
```

Each part of that sentence is there because leaving it out is wrong. The model checker in
[`decide_tests.blood`](../agent/affected/decide_tests.blood) tries every order of edits, looks and questions in a world of three
files, against the code that ships. It finds no wrong skip, and it does find one for each of these shortcuts:

| Shortcut | How it goes wrong |
|---|---|
| Note only what was found | A file that was missing appears, and is used from then on |
| Compare with the last commit | A test was skipped, then two commits change and the second one looks harmless |
| Take the fingerprints at the end | A file changed during the run, so the note describes something the test never saw |
| Note only what ran, not what was looked at to get there | The choice between two files changes |

The decision has no `needs` in Blood, so the compiler refuses it a clock, a file or a random number.

## What is a look?

The rule is only as good as the notes. So whatever isn't understood finely counts coarsely, and a coarse look only runs more tests.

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

Chromium forgets what ran when a page goes, so there a test with two documents always runs. Nosferatab keeps it.

## What can nobody see from here?

These could make a skip wrong. That is why this only watches for now:

- **A server that isn't in the folder**, and its data. Name its version in `version`.
- **Time and chance.** A test that depends on the date or on luck isn't a repetition, but looks like one.
- **Settings of a build that come from the environment** and not from a file.
- **A browser that a test starts by itself**, and files outside of the folder that it reads.
- **A source map that is wrong.**

What we tried: a React app with 27 tests on Linux, broken in 51 places, one after the other, with a build and a full run each time.
33 of the 51 made tests fail, and none of those tests would have been skipped. 58% of the tests would have run on average, 10 of 27 at
the median. Ten more changes of other kinds, such as a style, the server or a missing build, gave no wrong skip either. Taking the
notes made the suite about 8% longer.

Before anything is skipped for real, the alarms have to stay silent on your own app for a while. Even then the full suite belongs
before a merge: a skip saves time while you work, and a merge is no place for an assumption.

The notes stay on your computer. They hold names and fingerprints, no contents. Don't take them from a pull request, since
whoever writes them decides what is skipped.

## Which ways were weighed?

| Way | For | Against |
|---|---|---|
| By file, as `playwright test --only-changed` does it | Needs no notes | Follows only what the tests import, not the app behind the server |
| By loaded script | Simple, no wrong skip in our tries | A bundle is one script, so 82% of the tests ran after a change |
| By function, as here | About half of the tests | Needs source maps, and everything that isn't a function has to be noted as well |
| By line or branch | A little finer | A branch that wasn't taken still was a look at its condition. Little gain for more that can go wrong |
