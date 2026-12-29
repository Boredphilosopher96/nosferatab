# Sign-ins, secrets and the sandbox

How an agent tests behind a login without ever holding the password, and what a hostile page can reach. State of each part:
[section 8](#8-the-parts).

## 1. The problem

A password in the prompt, an environment variable or a page field can be read by the agent, logs and any page script
(`document.querySelector('#password').value`). Searching output for it fails on `btoa(value)`. But the page only needs
*some text* in the field so its checks pass; only the **server** needs the real password.

## 2. The idea: the page gets a stand-in

```mermaid
sequenceDiagram
  participant A as Agent
  participant P as Page process: V8, layout, pictures
  participant K as Keeper process
  participant S as acme.okta.com
  A->>P: fill #password with secret "okta"
  P->>K: "okta", for a page at https://acme.okta.com
  K->>P: stand-in Nt1-x7Kq…
  P->>K: POST /login, password=Nt1-x7Kq…
  K->>K: right origin? verified certificate? whole value of a field?
  K->>S: POST /login, password=the real one
  K->>P: the answer, with any echo of the password replaced
```

The password lives in the keeper, a second process, for one request. The page process (scripts, V8, image decoders) never
receives it, so **even a page that takes over that process can't read it**, and nothing needs redacting: `evaluate`,
screenshots, CDP events and crash reports hold only the stand-in. Elsewhere a stand-in is 24 meaningless characters.

### When the keeper swaps it

All must hold, or the request fails with a reason:

1. The request goes to an **origin of the secret**: equal scheme, host and port, no wildcards.
2. `https` with a system-trusted certificate (`ignoreHTTPSErrors` turns secrets off); `http` only for loopback.
3. `POST`, `PUT` or `PATCH`, with the stand-in in the **body**, never the address or a header.
4. It is the **whole value** of a form field, multipart part or JSON string, escaped as that format needs.
5. At most 5 minutes old, to the same path as the first time.
6. Sent by a page at an origin of the secret.

A redirect is a new request and passes the same test. The keeper trusts nothing from the page process: it re-parses the
address (`https://a.test\@b.test/` is two hosts to libcurl and browsers), drops `Host`, `Content-Length` and `Range`, and
reports answer sizes after replacement, since real ones reveal the password's length.

The keeper starts only with `--secrets` or a profile (1.3 MB, ready in 4 ms on Linux). Its socket serves one thread, so a
browser with secrets runs its contexts in one lane.

### Where the idea ends

- **Pages that transform the password in the browser** (hashing, SRP, encryption) send a wrong one; we say no request
  carried it. `--in-page` for those is not built.
- **The right server can be made to repeat it**, if an agent puts the stand-in in a "display name" field. Rules 4 and 5
  make that hard; `--path /login` closes it.
- **One-time codes** go into the field as they are; a code is worthless after 30 seconds or one use.

## 3. The vault

```text
$ nosferatab vault add okta --origin https://acme.okta.com --user sam@acme.test
Password for okta, to be used on https://acme.okta.com only (not shown):
Key for one-time codes, or Enter for none (not shown):
Saved. Agents can use it as "okta" on https://acme.okta.com only.
```

The password is read from the terminal device, never a pipe, argument or history. **No command shows a secret** or changes
its origin. `vault list` shows names, origins, users; `vault log` each use; `vault remove` forgets one.

**The key** is one random 32-byte key in the login Keychain, readable by our signed program only; another program must ask
and the person sees it. Files are sealed with AES-256-GCM, a fresh HKDF salt per write, and the file name as authenticated
data. On Linux the key is a file that protects only from other users. After an update macOS asks once more, until releases
are signed with a stable Apple team identity; a self-made certificate likely won't stop that
([partition lists](https://developer.apple.com/forums/thread/845980)). Touch ID per secret (`--ask`) needs a signed app
bundle ([TN3137](https://developer.apple.com/documentation/technotes/tn3137-on-mac-keychains)).

**Who may use what:** `nosferatab mcp --secrets okta,github`. Without the flag there is no keeper, no secret and no extra
tool text (510 bytes with it).

### When the person is asked

An agent with a shell could write `--secrets` itself, so the keeper also asks, with Touch ID or the Mac's password. Not yet
tried with a person.

| The secret is for | Asked |
|---|---|
| Loopback origins only | Never: tests run unattended |
| Anything else | At the first password a browser session sends to an origin and path |
| Stored with `--ask always` | Each time it is sent |

A yes covers that path alone. No answer in a minute, or a no, gives the agent `needs_person`; after a no the secret rests ten
minutes. Linux can't ask, so a real site's password is refused there unless stored with `--ask never`.

**This holds only if nobody can go around our program.** `DYLD_INSERT_LIBRARIES` could read the key as us. The hardened
runtime stops that: `tools/sign-mac.sh` signs with it, giving up only what V8's compiler needs, and a build without it
refuses the Keychain. Never run foreign code under the signature that opens the vault. With System Integrity Protection
off, keep no real passwords.

## 4. SSO: one password, many sites

A secret names the origins where it is *typed* (`acme.okta.com`), never the apps behind them, so one entry serves them all.
`sign_in` follows redirects to the provider, fills user, password and code as each is asked, and stops once it leaves the
provider (about 30 ms locally).

- The password is sent **once per call**, so a wrong one doesn't lock the account.
- Fields are found as password managers do: `autocomplete`, then type, then name.
- An unknown question ("Stay signed in?") ends the walk; the agent continues.
- `open` says in one line when it lands on a sign-in page a granted secret fits.
- A field belongs to the origin of its own document. Hidden, tiny or off-screen frames get nothing, nor do sandboxed frames
  without `allow-same-origin` or a stranger's frame inside the provider's page.

### What if only a person can sign in?

```text
$ nosferatab login https://shop.acme.test/ --profile acme
Open this in your browser, sign in, and press Done:
http://127.0.0.1:41873/5C0B…
Saved. This browser starts with it: nosferatab mcp --profile acme
```

The person's browser shows the page live and passes on input. Done, Ctrl-C or 15 idle minutes saves the profile. The address
holds 128 random bits; `Host` and `Origin` must match it, so websites can't reach it; one viewer at a time; the socket's
eleven calls run no script and read no cookie. What the person types goes to the page process, so the site's scripts can
read it, as in any browser. Start `login` in your own terminal: an agent with a shell could learn the address.

Not working yet: most captchas, popup windows, `<select>`, file pickers. Passkeys never will.

## 5. Profiles

`--profile acme` keeps cookies (session cookies too), `localStorage`, IndexedDB, `caches` and the origin private file
system. Without a name everything is discarded, as tests need.

- Sealed files, one for cookies and one per origin, opened only by the keeper. An origin is read before its first script
  (about 15 ms for 5 MB).
- Written a second after a change, atomically. Two browsers on one profile merge per cookie, item and database; the last
  save wins inside one database.
- An origin over 60 MB stops being saved, with a warning. A damaged storage file is left alone and the page gets empty
  storage; damaged cookies stop the start. `profile remove` clears it.
- In a named profile `HttpOnly` values are hidden from drivers and `storageState()`; `--show-cookies` returns them.
- A login from `session` or a restored state stops saving to the profile, so it never replaces the person's own.

A signed-in agent can do whatever its user can: use an account with the least rights the test needs.

## 6. The sandbox

The danger is native code parsing a stranger's bytes: V8's compiler, Skia's decoders, HarfBuzz, FreeType, libcurl. Assume
one has a hole and the page runs machine code in our process.

| It wants | Without a sandbox | With it |
|---|---|---|
| Passwords | It can open the vault as the keeper does | No |
| `~/.ssh`, `~/.aws`, other projects | Yes | No |
| To start programs or persist | Yes | No |
| To write files | Everywhere | Working folder, `--out`, temporary files |
| The network, `localhost` included | Yes | Yes |
| Other contexts in the process | Yes | Yes: use separate browsers |

macOS uses `sandbox_init`, as Chromium's helpers do. Order: start the keeper, close the door, then load anything of a page.

- **Reading**: system files, fonts, working and temporary folders, the page's folder for `capture`, `--files DIR`. Started
  in the home folder or above, it gets none of it.
- **Writing**: there, only `.png`, `.jpg`, `.mp4`, and JSON in `--out`, so a captured process can't write a git hook.
- **Downloads** also go anywhere in the enclosing git repository, under their number and unreadable; with `behavior:
  "allow"` a new name ending like data (`.csv`, `.pdf`, `.xlsx`) is kept. A refused download shows in Playwright only as
  `canceled`; the reason is on the page console. Another folder: `--files=/some/folder`, which pages can then read.
- **Always closed**: our data folder, the Keychain service, starting programs. The process checks after entering and loads
  nothing if they are open.
- Playwright adds `--no-sandbox`, which is ignored. `--no-sandbox` can't combine with `--secrets`. `compare --reference
  chromium` runs unsandboxed and says so.
- Rules: `native/guard/sandbox.blood`; `tools/check-sandbox.py` checks them from outside. Tests must cover a system service
  working on our behalf and a descriptor opened before the door closed.

Compiling the rules costs 6 to 8 ms, so the folder-free rules are compiled once into `nosferatab-rules` in
`getconf DARWIN_USER_CACHE_DIR` (or `rules` in `NOSFERATAB_HOME`), keyed by a hash of rules and macOS build; folders come as
`sandbox_extension_issue_file` grants. Deleting it is safe. It counts only as a single-link 0600 file in our 0700 folder,
else it is compiled again.

**On Linux** (`native/guard/nt_wall.c`) the rules are the same, and two parts enforce them:

- **A list of allowed system calls** (seccomp) for every thread. Not on it: starting programs, debugging or signalling other
  processes, Unix sockets (Docker's would start a program for whoever asks), and typing into the terminal.
- **The porter**, a second process that opens, renames and removes files. The kernel stops a thread that names a file and
  asks the porter, which finds the file's real path, compares it with the rules, and hands over the open file. It reads
  nothing from the page's process but paths. Landlock alone can't do this: it knows folders, but no names like `*.png`.

It costs about 5 ms at start, in which a driver on a pipe already gets answers but no page is made. It needs no rights, and works in Docker's default setup. It needs Linux
5.9 and permission to use seccomp. Where that is missing, pages run without a sandbox and a line says so;
`--secrets` and `--profile` refuse to start. Weaker than on macOS: passwords rest in a file, since there is no Keychain.

**Without the sandbox the keeper isn't enough** against machine code in the page process: store only made-up passwords. The
keeper enters a stricter sandbox after reading the vault, disables core dumps and refuses debuggers.

## 7. What this does not protect from

- **A program running as you**, including an agent with a shell: it can replace `nosferatab`, listen on `localhost` in
  place of your test server, or start us with any stored secret. Give loopback origins only test passwords.
- **A page the right server shows later.** Only the answer to the request carrying the password is searched for echoes. A
  stand-in sent as a display name stores the password there. `--path` closes it.
- **A page its own server sandboxes** (`Content-Security-Policy: sandbox`): we still fill by its address; only that server
  gets the password.
- **Echoes in unusual encodings** (Base64, UTF-16, double-escaped, uppercased, partial).
- **Guessing, where a server echoes input**: whole passwords, many per request, without lockout. Use a password in no list.
- **Other local users, with `serve`**: any program can connect to its port and drive the browser with its secrets. `mcp`
  has no port.
- **A system without the [sandbox](../SECURITY.md)**: a page that took over native code can read the vault.
- **The site itself**, and whoever controls its server.
- **A signed-in agent**, which acts as that user.
- **Session lifetime**: `profile remove` forgets our copy but doesn't sign out.

## 8. The parts

| Part | Where | State |
|---|---|---|
| Sealing, stand-ins, one-time codes, keeper messages | `engine/vault` | Built |
| Keychain, terminal, sandbox entry | `native/guard` | Built |
| Keeper | `app/keeper.blood`, `app/profile.blood` | Built |
| Page process's `Fetcher` routing stand-ins to the keeper | `app/kept.blood` | Built |
| `vault` commands | `app/vault.blood`, `app/data.blood` | Built |
| `sign_in`, `act`'s `secret` | `agent/driver/sign_in.blood`, `secrets.blood`, `agent/mcp/sign_in.blood` | Built |
| CDP `Nosferatab.signIn`, `Nosferatab.fillSecret` | `agent/cdp/sign_ins.blood` | Built |
| Profiles | `agent/driver/profile.blood`, `engine/store/profile.blood` | Built |
| Sandbox | `native/guard/sandbox.blood`, `app/sandbox.blood` | Built |
| `login` with a live view | `app/login.blood`, `agent/cdp/viewer.blood` | Built, not tried on a Mac |
| Hardened runtime | `tools/sign-mac.sh` | Built, checked on an M1 |
| Asking the person | `app/keeper.blood`, `nt_guard_ask` | Built, not tried with a person |
| `--in-page` | | Not built |

**Tests.** `harness/idp/check.py out/nosferatab` runs a local identity provider with a made-up account and attacking pages
(look-alike origin, exfiltrating scripts, a `307` to a stranger, echoes), talks to the keeper as hijacked native code would,
then searches every output, and on Linux the page process memory, for the password. It must find it in the keeper's memory,
or the search proves nothing. `node harness/idp/login-check.mjs out/nosferatab` checks `login` with Chromium as the
person's browser.

**Rules for changing this code:** remove a secret from places instead of guarding it there; bind every secret to a place,
since the likely attacker is a page talking an honest agent into something; only the keeper's check as the request leaves
is security, earlier checks are for good errors.
