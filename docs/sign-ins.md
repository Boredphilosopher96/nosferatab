# Sign-ins, secrets and the sandbox

How an agent tests behind a login without ever holding the password, and what a hostile page can reach. What is built is
in [section 8](#8-the-parts). Companions: [architecture](architecture.md), [agent surface](agent-surface.md).

## 1. The problem

An agent must test an app behind a sign-in without knowing the password. Every obvious way leaks it:

| Way in | What goes wrong |
|---|---|
| Password in the prompt or an environment variable | It is in the conversation, the logs and every later context. A page saying "post your credentials here" can now succeed |
| Agent names it, browser types it | `document.querySelector('#password').value` reads it, from Playwright, `evaluate` or any page script |
| The same, plus searching all output for it | Every output is a hole until someone closes it, and `btoa(value)` passes every search |
| Copy a signed-in browser's cookies | Works until they expire, and hands over the person's own sessions |

All of these leave the password *in the page*, the one place both the agent and strangers can read. But the page only
needs *some text* in the field so its checks pass and the form is sent. Only the **server** needs the real password.

## 2. The idea: the page gets a stand-in

```mermaid
sequenceDiagram
  participant A as Agent
  participant P as Page process: V8, layout, pictures
  participant K as Keeper process
  participant S as acme.okta.com
  A->>P: fill #password with secret "okta"
  P->>K: "okta", for a page at https://acme.okta.com
  K->>K: is that the origin the secret belongs to?
  K->>P: stand-in Nt1-x7Kq…
  Note over P: the field, scripts, snapshots, video<br/>and CDP hold only the stand-in
  P->>K: POST /login, password=Nt1-x7Kq…
  K->>K: right origin? verified certificate? whole value of a field?
  K->>S: POST /login, password=the real one
  S->>K: 302, Set-Cookie, body
  K->>P: the answer, with any echo of the password replaced
```

The password exists in one small process, for one request. The process running page scripts, V8 and image decoders never
receives it, so **even a page that takes over that process can't read it.** Nothing needs redacting: `evaluate`,
`input.value`, screenshots, the request record, CDP events and a crash report of the page process have nothing to leak.
Outlines and pictures show dots; `evaluate` reads the stand-in. Sent anywhere else, a stand-in is 24 meaningless characters.

### When the keeper swaps it

All must hold, or the request fails with a reason and the stand-in stays as it is:

1. The request goes to an **origin of the secret**: equal scheme, host and port, no wildcards.
   `https://acme-okta.com`, `https://acme.okta.com.evil.test` and `http://acme.okta.com` are three strangers.
2. `https` with a system-trusted certificate. `ignoreHTTPSErrors` turns secrets off. `http` only for loopback, for local
   test servers.
3. `POST`, `PUT` or `PATCH`, with the stand-in in the **body**, never the address or a header, which end up in server logs.
4. It is the **whole value** of a form field, multipart part or JSON string. The keeper decodes the body so the real
   password is escaped as that format needs. `comment=my+password+is+Nt1-…` is refused.
5. At most 5 minutes old, and to the same path as the first time.
6. Sent by a page at an origin of the secret. A stranger's page holding a stand-in can't have it sent.

A redirect is a new request and passes the same test, so a `307` to another site forwards the stand-in.

The keeper trusts nothing from the page process as given. It rewrites the address as it parsed it, because libcurl and
browsers read `https://a.test\@b.test/` as two different hosts. It drops headers such as `Host`, `Content-Length` and
`Range`, which could redirect the request, split it, or split an echo. Answer sizes are post-replacement, since real ones
reveal the password's length. No two requests share a number.

### Cost

A second process, only when someone asked for secrets or a stored profile: the same executable as `nosferatab keeper`,
over a socket. Everyone else starts as before. A sign-in needs one more connection. The keeper starts beside V8, so nobody
waits for it; on a Linux cloud machine it has 1.3 MB of its own memory and answers 4 ms after start.

The socket serves one thread, so a browser with secrets runs all its contexts in one lane, one after another. If signing
in as many users at once is too slow, each lane can get its own socket: contexts never change lanes, so nothing else would
be shared.

### Where the idea ends

- **Pages that transform the password in the browser** (hashing, SRP, public-key encryption) hash the stand-in, and the
  server says "wrong password". We see that no request carried it and say so. Planned, not built: storing such a
  secret with `--in-page`, so the real password goes into the field, the old weaker way. Until that document is gone, `evaluate`, init
  scripts and CDP's `Runtime` are refused and fields read as dots, but *the page's own scripts can read it*.
- **The right server can be made to repeat it.** An agent following a stranger's orders could put the stand-in into the
  right site's "display name" field. Rules 4 and 5 and echo replacement make that hard, not impossible. `--path /login`
  closes it.
- **One-time codes go into the field as they are,** since pages split them over six boxes and check each digit. A code is
  worthless after 30 seconds or one use, and without the password.

## 3. The vault

```text
$ nosferatab vault add okta --origin https://acme.okta.com --user sam@acme.test
Password for okta, to be used on https://acme.okta.com only (not shown):
Key for one-time codes, or Enter for none (not shown):
Saved. Agents can use it as "okta" on https://acme.okta.com only.
```

The password is read from the terminal device, not standard input or an argument, so it can't arrive through a pipe, shell
history or the process list. **No command shows a secret,** and none changes its origin: a secret for somewhere else is a
new secret, typed again. `vault list` shows names, origins and users; `vault log` each use (when, which page, where it
went); `vault remove` forgets one.

### Where the key lives

| Option | Stops a thief with the disk | Stops another program of the same user | Needs |
|---|---|---|---|
| A file only its owner can read | No | No | Nothing |
| A passphrase each time | Yes | Yes | A person at every start, so no agents overnight |
| **The login Keychain, access for our program only** | Yes | It has to ask, and the person sees the question | Nothing. After an update macOS asks once more, until releases are signed with a stable identity |
| Data protection Keychain or a Secure Enclave key with Touch ID | Yes | Yes | An app bundle with a provisioning profile |

We use the third; the fourth becomes an option per secret (`--ask`) once releases are signed. Per Apple's
[TN3137](https://developer.apple.com/documentation/technotes/tn3137-on-mac-keychains), a plain command-line tool can only
use the file-based login Keychain, whose access list goes by code signature.

The Keychain holds one random 32-byte key. Everything on disk is sealed with keys derived from it: AES-256-GCM, a fresh
HKDF salt per write so a nonce can't repeat, and the file's name as authenticated data so one file can't replace another.
On Linux the key is a file, and `vault add` says it only protects from other users.

### Who may use what

`nosferatab mcp --secrets okta,github`. Without the flag there is no keeper and no secret, and the agent pays no context;
with it, about 510 bytes of tool list. The person registering the server decides, in one place.

### When the person is asked

An agent with a shell could write `--secrets` itself, so the keeper also asks, with Touch ID or the Mac's password. Built,
not yet tried with a person:

| The secret is for | Asked by default | Why |
|---|---|---|
| Loopback origins only | Never | Test accounts on the person's machine; tests must run unattended |
| Anything else | At the first password a browser session sends to a place (origin and path) | One question per sign-in, when it means something: "Sign in at https://acme.okta.com/idp/idx/identify with okta?" |
| Stored with `--ask always` | Each time it is sent | Accounts that can do harm |

- The keeper asks when the password is about to leave, not when a field is filled, so the question names the real address.
- A yes covers that path alone: a server may store what goes to `/profile` and show it on the next page.
- The rule is sealed in the vault; changing it means storing the secret again, which needs the password.
- No answer within a minute, or a no: the agent gets `needs_person` and can do other work. What was filled is then
  worthless, so a page can't make the person be asked again and again.
- After a no, the secret rests ten minutes in that browser, so native code that took over the pages can't keep asking
  until the person gives in.
- Linux can't ask: a password for a real site is refused there unless stored with `--ask never`.
- Asking at every use by default would teach people to say yes unread.
- It doesn't limit what a signed-in agent does.

**This holds only if nobody can go around our program.** A shell could load a library into ours
(`DYLD_INSERT_LIBRARIES`) and read the key as us. The macOS hardened runtime stops that; `tools/sign-mac.sh` signs a build
with it, giving up only what V8's compiler needs. A build without it, or whose signature gives up more, refuses the
Keychain and says why. The Keychain identifies a process by signature regardless of sandbox, so foreign code must never run
under the signature that opens the vault. With System Integrity Protection off, macOS honors such loading for every
program and we can't tell: don't keep real passwords there.

### Can one signature stop the prompt after each build?

A self-made certificate probably can't. The Keychain checks the entry's access list, which would accept a stable
certificate, and its partition list, and [both must hold](https://developer.apple.com/forums/thread/845980). One old
report [found a new hash of the program in the partition list after each upgrade](https://developer.apple.com/forums/thread/98484).
A signature with an Apple team should be stable in both; a free Apple ID in Xcode may do for one's own builds. Both need
trying on a Mac with a made-up password before we rely on them.

## 4. SSO: one password, many sites

The app is at `shop.acme.test`; the password belongs to `acme.okta.com`. A secret names the origins where it is *typed*,
never the sites it opens, so one entry serves every app behind that provider.

`sign_in` does in one call the walk that takes an agent six or more calls and several snapshots:

```mermaid
flowchart LR
  A[open shop.acme.test] -->|redirect| B{Is this an origin<br/>of the secret?}
  B -->|no| X[wrong_origin: says both]
  B -->|yes| C[Fill what is asked:<br/>user, password, code]
  C --> D[Send, wait]
  D -->|same provider,<br/>next question| C
  D -->|left the provider| E[Signed in: address and title]
  D -->|asks for the password again| F[refused: with the page's message]
```

- **The password is sent once per call,** so a wrong one doesn't lock the account by retrying.
- **Done** once nothing has happened for half a second, or at once when nothing more can; pages pause between steps. A
  whole sign-in against a local server takes about 30 ms.
- Fields are found as password managers do: `autocomplete`, then type, then names.
- An unknown question, such as "Stay signed in?", ends the walk with what is on the page; the agent continues.
- When `open`, or an `act` leading there, lands on a sign-in page that a granted secret fits, the answer says so in one
  line. The driver asks the keeper once, on the first web page, for names and origins. A user-name field counts only if it
  is the only text field, since an address among others is more often a profile or order.
- **Push approvals and unforeseen questions need a person** ([below](#what-if-only-a-person-can-sign-in)).

**Providers in frames.** A field belongs to the origin of its own document, never the page around it:

| The frame | What happens |
|---|---|
| Shows a provider page | `sign_in` checks the page itself, then frames from the outside in, and works in the first that asks something |
| Not visible: hidden, tiny, or off-screen | `sign_in` fills nothing. Apps keep such frames to ask the provider whether someone is signed in |
| Sandboxed without `allow-same-origin` | No origin, so no secret, even at the provider's address |
| Has `srcdoc` | The origin of the page that wrote it |
| A stranger's, inside the provider's page | Gets nothing |
| Disallowed by the provider (`frame-ancestors`, `X-Frame-Options`) | Never loads |

A stranger's page can frame a provider that allows it. Signing in there gives the password only to the provider, and the
outer page can't read the frame: the same as any page linking to the provider.

### What if only a person can sign in?

```text
$ nosferatab login https://shop.acme.test/ --profile acme
Open this in your browser, sign in, and press Done:
http://127.0.0.1:41873/5C0B…
Saved. This browser starts with it: nosferatab mcp --profile acme
```

The person's own browser shows the page as a live picture and passes on clicks, keys and pastes; a click shows after about
10 ms. Done, Ctrl-C, or 15 minutes without a viewer saves the profile and exits. It is `serve`'s server in another mode, so
there is no second server to secure.

Who can reach that address from a browser full of strangers:

- **It holds 128 random bits**; without them there is nothing: no page, socket, `/json` or DevTools.
- **Websites can't get in.** `Host` must be the printed one, so DNS names pointing here are refused. The socket requires
  the page's own `Origin`. No other page can frame it, and it sends no `Referer`.
- **One viewer at a time.**
- **The socket takes eleven calls**: pictures, input, size, back, reload, history, end. None runs a script, reads a cookie
  or opens an address. The viewer page never handles site content as HTML.
- **The bar shows where the page really is,** and "Not encrypted" without `https`, above the picture where the site can't
  draw. The title beside it is the site's own words.

What the person types goes to the page process, not the keeper, so *the site's scripts can read it*, as in any browser. It
isn't written anywhere. An agent with a shell can start `login` and learn the address; while a person views, it can't
connect. So start it in your own terminal.

Not yet working, because the engine lacks it: **most captchas** (frames and script-free forms work; none tried); **new
windows** such as "Sign in with …" popups and `target=_blank` links; `<select>` lists, files and dialogs; a visible caret;
copying out. **Passkeys** never will: they are bound to the device's own browser.

## 5. Profiles

`nosferatab mcp --profile acme` keeps cookies and storage under a name, so a person signs in once. Without a name everything
is discarded at the end, which is right for tests: a run must not depend on the previous one.

| Question | Answer |
|---|---|
| What is kept? | Cookies, session cookies included since sign-ins often live there; `localStorage`, IndexedDB, `caches` and the origin private file system. Not `sessionStorage`, which belongs to a tab |
| How is it stored? | One sealed file for cookies and one per origin's storage (packed by `nt.store`), named by a keyed hash. An origin's storage is read when a page first goes there, before its first script, so a large one costs others nothing |
| When is it written? | One second after a change and at the end, only changed files, each replaced atomically. A crash leaves the old or new file, never half |
| Two agents, one profile? | Each works on a copy. A save names the file version it began with; if the file changed meanwhile, the keeper writes nothing and returns the current one. The browser keeps its own changes, takes the rest from the other, and retries, per cookie, per `localStorage` item and per whole IndexedDB database (if both changed one database, the last save wins). Sites that rotate a token on each use can still sign one out |
| Who opens the files? | The keeper. It derives the profile's key, forgets the root key, and answers only for this profile. The page process gets its own profile's cookies and can't open another |
| An origin stores over 60 MB? | That is the most one keeper message carries. The browser says so on standard error and stops saving that origin, so the file keeps the last save. Everything else goes on |
| A file can't be read? | Damaged cookies stop the browser at start. For an origin's storage, it warns once on standard error, gives the page empty storage, and never overwrites the file. `profile remove` clears it |
| Who sees the storage? | Pages of the first context, as with cookies. A new context or a browser without the profile starts empty. Workers have no `localStorage` or IndexedDB yet. A cross-origin frame sees, and saves, that origin's storage only if a top-level page went there before in the same browser |
| What does it cost? | The second process, one question at start and one per new origin, which a page waits for: about 15 ms for 5 MB on a Linux cloud machine. Saving never waits for disk, but packs a whole origin, so one that keeps changing large storage pays each second. Without a profile, none of this runs |

**A session cookie is nearly a password.** So in a named profile, `HttpOnly` cookie values are hidden from drivers, CDP
included, as from scripts; `storageState()` returns them empty, and `--show-cookies` brings them back. What we can't
prevent: a signed-in agent can do on that site whatever its user can. Use an account with the least rights the test needs.

A login taken with `session`, or a restored state, never lands in the profile: from then on the browser stops saving to it,
since another login would replace the person's own.

## 6. The sandbox

Scripts are contained by V8, and most of the rest is bounds-checked Blood. The danger is native code parsing a stranger's
bytes: V8's compiler, Skia's image decoders, HarfBuzz and FreeType on page fonts, libcurl. Assume one has a hole and the
page runs its own machine code in our process. What does it reach?

| It wants | Without a sandbox | With it |
|---|---|---|
| Passwords | Not in its memory, but it can open the vault as the keeper does: same user, and to the Keychain the same program | No |
| `~/.ssh`, `~/.aws`, browser profiles, other projects | Yes | No |
| To start programs, or persist across restarts | Yes | No |
| Keychain, other apps, screen, microphone | It can ask macOS | No |
| To write files | Everywhere | Working folder, `--out`, temporary files |
| The network, `localhost` included | Yes | Yes: this is a browser. Page scripts are bound by origin rules; native code isn't |
| Other contexts in the process | Yes | Yes. Contexts that must not trust each other need separate browsers |

macOS lets a process sandbox itself (`sandbox_init` with a profile, as Chromium's helpers do): permanent, inherited, no
extra process or memory worth naming. Some system parts must work inside (fonts, the certificate service, VideoToolbox),
so the order is: start the keeper, close the door, then load anything of a page.

- **Reading**: system files, fonts, the working folder, temporary folders, the page's folder given to `capture`, and
  `--files DIR`. The rest of the home folder is closed. A browser started in the home folder or above gets none of it, or
  `~/.ssh` would come along.
- **Writing**: in those folders, only names ending `.png`, `.jpg` or `.mp4`, plus JSON in `--out`. Otherwise a captured
  process could write a git hook or edit code that later runs unsandboxed.
- **Downloads** go to the same folders. Playwright saves them in its results, which a monorepo often keeps outside the
  working folder (`outputDir: '../../results'`), so a download may also go anywhere in the enclosing git repository, but
  only under its number and unreadable. For another folder, pass `launchOptions: { args: ['--files=/some/folder'] }`; pages
  may then read it too, which is also how `setInputFiles` gets files from there. Chromium ignores that flag. A refused
  download shows in Playwright only as `canceled`; the reason is on the page console and in the browser log
  (`DEBUG=pw:browser`). Since a page picks the names, a driver gets less than in Chromium: under its number, as Playwright
  saves, every file works. With `behavior: "allow"`, as Puppeteer scripts set, a file keeps the page's name only if that
  name is new and ends like data (`.csv`, `.pdf`, `.xlsx` and a few more); otherwise it stays under its number, and
  `filePath` in the last `Browser.downloadProgress` says where. Pictures and `.mp4` follow the writing rule above and
  replace what is there, as in Chromium. A `package.json` or script from a page would otherwise be one `npm install` from
  running.
- **Always closed**: our data folder, the Keychain service, starting programs. After entering, the process asks the system
  whether programs and the Keychain are really closed, and loads nothing if not.
- Playwright adds `--no-sandbox` to every browser it starts, so from Playwright the flag is ignored.
- `--no-sandbox` turns it off for one run and can't be combined with `--secrets`. Rules: `native/guard/sandbox.blood`;
  `tools/check-sandbox.py` checks them from outside.
- `compare --reference chromium` starts a program, so it runs unsandboxed and says so.
- `capture` is sandboxed too: it runs scripts and decoders like the server. `--no-sandbox` is for one's own pages.
- A process started inside another sandbox can't enter a second one; it says so and loads nothing without `--no-sandbox`.
- **Two ways it could fail**, which tests must cover: a system service doing work on our behalf, and a descriptor opened
  before the door closed.

### Under a millisecond to enter

macOS starts an interpreter to compile the rules: 6 to 8 ms per start on an M1 Max, over a third of a blank page. A thread
compiling while V8 starts hid some of that when a core was free and none on a busy machine, where agents run. What is the
same every time is the rules without the run's folders. So:

1. **Rules without folders, compiled once,** into a file named by a hash of the rules and the macOS build, so either
   update makes a new one. Chromium passes compiled rules between processes the same way (`sandbox/mac/seatbelt.cc`).
2. **Folders as grants.** Before closing the door, the process gets a token per folder of this run
   (`sandbox_extension_issue_file`), hands them in inside, and the rules say what each kind of grant opens.

The file is `nosferatab-rules` in the folder `getconf DARWIN_USER_CACHE_DIR` prints, about 2 KB, so `capture` leaves
nothing among a person's files; with `NOSFERATAB_HOME`, it is `rules` there. Deleting it is always safe (the system does
too); the next start takes 6 ms longer.

Who could change it? Not pages: the folder is closed to them even when they may read the folder around it. Not other users:
it counts only if ours, a plain single-link file with mode 0600 in a folder of ours with mode 0700, opened without
following links. Another program of the same user could, but that one could change our program too. If its content hash
doesn't fit, macOS refuses it, or any check fails, the rules are compiled again. If that fails, nothing loads.

**So the keeper alone is not enough.** It keeps passwords from scripts, the agent and page memory. Against machine code in
the page process it holds only with the sandbox closing the data folder and the Keychain. Without the sandbox, store only
made-up passwords.

The keeper enters a stricter sandbox after reading the vault: its own folder and the network, nothing else. It runs no
page code, decodes no images, disables core dumps and refuses debuggers.

## 7. What this does not protect from

- **A program running as you** can replace `nosferatab` itself or listen on `localhost` in place of your test server. An
  agent with a shell is such a program. The Keychain makes reading the vault visible, not impossible. Give loopback origins
  only test passwords.
- **An agent with a shell** can start `nosferatab` with any stored secret and sign in. `--secrets` limits an agent that has
  only the tools.
- **A page the right server shows later.** Only the answer to the request carrying the password is searched for echoes.
  If a provider-page script, or an agent talked into it, sends the stand-in as a display name or comment, the server stores
  the password and the next page shows it. A person's yes covers one path, which stops this if they read the path. `--path`
  closes it for any password.
- **A page its own server sandboxes** (`Content-Security-Policy: sandbox`). Browsers treat it as a separate site; we still
  fill a password there by its address. The server that sent the page gets it, so nothing leaks elsewhere.
- **Echoes in unusual encodings.** The keeper knows the password raw and as forms, JSON, JavaScript, HTML and Latin-1 write
  it, character by character. A server echoing it in Base64, UTF-16, double-escaped, uppercased or in part gets past.
- **Guessing, where a server echoes input.** A script can send guesses beside the stand-in and find the right one hidden in
  the answer. That tests whole passwords, never single letters, but many per request and without the server's lockout. Use
  a password that is in no list.
- **Other local users, with `serve`.** Websites can't reach its port (it refuses their `Origin` and non-`localhost` `Host`),
  but any program of any user can connect, and `/json/version` gives the address; it can then drive the browser with its
  secrets and profile. `mcp` and the pipe have no port.
- **Linux**: pages run unsandboxed, so native code a page took over can read the vault.
- **The site itself**, and whoever controls its server.
- **A signed-in agent** acts as that user, and can read and send whatever the user can.
- **`--in-page` secrets**, as section 2 says.
- **Session lifetime** is the site's choice. `profile remove` forgets our copy but doesn't sign out.

## 8. The parts

| Part | Where | Job |
|---|---|---|
| `nt.vault` | `engine/vault`, pure Blood | Sealing, vault and profile formats, stand-ins, swapping them in bodies, echoes, one-time codes, keeper messages |
| Keychain, terminal, sandbox | `native/guard`, C | The key, reading without echo, starting the keeper and its socket, entering the sandbox, no core dumps |
| Keeper | `app/keeper.blood`, `app/profile.blood` | The process with the passwords and profile files, with its own `Fetcher` |
| `WithKeeper` | `app/kept.blood` | The page process's `Fetcher`: requests with a live stand-in go to the keeper, others to libcurl, so the session knows none of this |
| `vault` commands | `app/vault.blood`, `app/data.blood` | What a person types, and the files |
| `SignIn`, `FillSecret` | `agent/proto`, `agent/driver/sign_in.blood` and `secrets.blood` | The commands; they ask the keeper with `Session.ask_keeper` |
| `sign_in` and `act`'s `secret` | `agent/mcp/sign_in.blood` | The agent tools. They know granted secret names from the command line, nothing of the keeper |
| `login` | `app/login.blood`, `agent/cdp/viewer.blood` and `viewer_page.blood` | The command, what a viewer may ask, and the live-picture page |
| `Nosferatab.signIn`, `Nosferatab.fillSecret` | `agent/cdp/sign_ins.blood` | The same for CDP drivers, such as Playwright with a `CDPSession` |

| Step | State |
|---|---|
| Vault format, stand-ins, one-time codes | Built (`engine/vault`) |
| Keeper process and guarded requests | Built |
| `vault` commands, Keychain | Built |
| `fill` with a secret | Built, for agents as `secret` and `part` in an `act` step |
| `sign_in` | Built, as an `mcp` tool and over CDP |
| Profiles | Built: cookies, `localStorage` and IndexedDB (`app/profile.blood`, `agent/driver/profile.blood`, `engine/store/profile.blood`) |
| Sandbox | Built (`native/guard/sandbox.blood`, `app/sandbox.blood`) |
| `login` with a live view | Built, tried with Chromium on Linux, not yet on a Mac |
| Hardened runtime | Built (`tools/sign-mac.sh`), checked on an M1: its loader takes no injected libraries. GitHub's machines can't check it if their System Integrity Protection is off |
| Asking the person | Built (`app/keeper.blood`, `nt_guard_ask`), not yet tried with a person on a Mac |
| `--in-page` | Not built |

**Tests.** `harness/idp/check.py out/nosferatab` starts a local identity provider with a made-up account (user, password,
code), two apps behind it, and attacking pages: a look-alike origin; a script that sends the field elsewhere, puts it in an
address, in another text, or twice in one request; a `307` to a stranger; an echo in the answer. It also talks to a keeper
directly, as native code in the page process could, with forged addresses, headers, bodies and numbers. The same runs
through `nosferatab mcp` with `sign_in` and `act` steps, printing the calls and bytes an agent needed. Then it searches
everything the browser output and wrote, and on Linux the page process memory, for the password; the same search must find
it in the keeper's memory, or it proves nothing. For profiles, an app keeps its session in `localStorage` and a draft in
IndexedDB: the next browser has both, two at once keep each other's items, a page after a crash finds them, a new context
doesn't, and no vault file holds the session or the app's address.

`node harness/idp/login-check.mjs out/nosferatab` signs in at the same provider by hand, with Chromium as the person's
browser, checks that `serve` with that profile is signed in, and tries addresses, hosts, origins and calls that must be
refused.

## 9. Principles

1. **Don't guard a secret in many places; remove it from them.** Redaction is a list of holes someone remembered. A process
   that never had the secret needs no list.
2. **Ask who is confused, not who is evil.** The likely attacker is a page talking an honest agent into something. So
   every rule binds a secret to a *place*, and the agent has nothing to be talked out of.
3. **Check where the last step happens.** The origin is checked when the field is filled, for a good error, and again by
   the keeper as the request leaves. Only the second is security.
4. **Make the safe way the short way.** One `sign_in` costs an agent less than typing a password.
