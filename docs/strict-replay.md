# Can a test run without its server?

A Playwright test of a React app spends much of its time on a server: a database has to be there, each answer takes a moment, and
when somebody else changes the test data, your test fails for no fault of yours. What if the browser wrote down what the server
said, and answered by itself the next time?

The danger is a recording that is too helpful. You break the code that saves an order, so that it sends the wrong price. The
recording has an answer to `POST /orders`, gives it, and the test passes. It would have failed with the real server.

So this one is strict: **a request that isn't exactly on the recording gets no answer, and the test fails and names it.**

## Use it

```js
import { test as base } from '@playwright/test'
import { replayed } from './replay/replay.mjs'     // the folder tools/replay
export const test = replayed(base)
```

    NOSFERATAB_REPLAY=record npx playwright test    # asks the server, and writes recordings/
    npx playwright test                             # tests with a recording don't ask it any more
    NOSFERATAB_REPLAY=off npx playwright test       # everything asks the server

Only what scripts ask for is recorded. What a test answers itself with `page.route` stays with the test. What it asks with
`request` or `route.fetch` goes to the server, as those don't pass through the page. Pages, scripts, styles and pictures still come from your build, so an edit shows. When the
app is meant to ask something else, the test fails with the request's name, and you record it again.

`replayed(base, { dir: 'recordings', headers: ['x-total-count'] })` names the folder, and headers of answers that your app reads
and that aren't kept otherwise. Playwright's report lists for each test which headers were left out.

## Which answer belongs to a request?

Finding it by address is not enough. `GET /orders` is asked before and after an order is added, and the answers differ. Handing
them out in the order they were recorded isn't enough either: React may ask once more or once less than last time, and then
everything after it is off by one.

A server is a state and a function. Reading leaves the state alone, and writing changes it. So an answer depends on two things,
the request and the writes before it, and those are what an answer is filed under.

```mermaid
sequenceDiagram
  participant P as Page
  participant R as Recording
  P->>R: GET /orders
  R-->>P: "0 writes, GET /orders": 240 orders
  P->>R: POST /orders {price: 19.50}
  R-->>P: "0 writes, POST /orders, this body": 201
  P->>R: GET /orders
  R-->>P: "1 write, GET /orders": 241 orders
  P->>R: POST /orders {price: 1950}
  R--xP: not on the recording, the test fails
```

A request is the same if method, address, body and the headers that say what is asked for are the same. The page's own origin is
left out, so the app may move to another port.

One gap is left. If a read is under way while a write is, nobody can say which state the server answered from. Such a recording
isn't written. The model checker in [`strict_tests.blood`](../engine/net/strict_tests.blood) tries every order of sending,
serving and arriving against the code that ships. It finds no answer in a wrong place, and finds one when only the number of
writes counts, or when only the beginning of a request is looked at. That the page then ends as it would have with the server was
proved in Lean for a server that is such a state and function.

## Does it notice what the server would have noticed?

We broke a React app with 27 tests in 51 places, one after the other, and ran the suite with its server and with recordings. With
the server 33 of the 51 changes made tests fail, 91 failures in all. With recordings the same tests failed every time, and none passed that
should not have. One change failed only with recordings: the app sent another `Content-Type`, which that server overlooks.

24 of the 27 tests could be recorded. The three others sign in or out. The requests to the server went from 58 to 9 in a run,
and recording twice gave the same files. The suite took 5.2 s instead of 5.4, since this server answers in 32 ms and most of a test is the browser.
What you gain with a server like that isn't time but that no database has to be there.

## What never gets into the file?

A recording is made to be committed. So these are the rules, and a test that breaks one of them isn't recorded and keeps asking
the server, with the reason in the report:

| What | Why |
|---|---|
| A request that signs in: a write with a password in it, or one whose answer sets a cookie | Even the digest of a password can be guessed from |
| An answer with the value of a cookie or of a token that went out, or with something that looks like a JWT | It would be a key to the server |
| An answer that sets a cookie which scripts can read | The page would miss it |
| A read beside a write, the same question with two answers, a redirect, a write that was given up | The answer would be a guess |
| Web sockets, event streams, service workers | They aren't recorded |

Of a request the file has the method, the address, the digest of the body, and only the names of headers such as `Authorization`
or `X-CSRF-Token`. Of an answer it has the body and a short list of headers. Cookies are never in it.

**Read the recordings before you commit them.** The bodies are what your server said, and only you know whether the names in them
are of real people. Use test data.

## What does it not tell you?

- **Whether the server still answers like this.** Run the suite with the server before a merge or every night. That also shows
  which recordings are old.
- **Who asked.** Only the name of `Authorization` is compared, so a test that mixes up two users can pass.
- **Time.** Answers come at once, so a test of a spinner may not see it. Data with dates in it grows old.
- **Work that a server does later**, such as a mail that is sent a minute after the request.

## Why not Playwright's own HAR replay?

It compares the body of a `POST` too. But it knows no order: the same request always gets the same answer, so a list that is read
again after a write still shows what was there before. And a HAR file has everything in it: in our try the password once
and the session cookie eight times.
