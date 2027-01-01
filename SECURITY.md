# Security

## Reporting a problem

**Don't open a public issue.** Use [Report a vulnerability](https://github.com/Boredphilosopher96/nosferatab/security/advisories/new)
on the Security tab; only the maintainer sees it.

Include the page or input that triggers it, the commit you built, the output of `nosferatab doctor`, and what an attacker
gains. Never include real passwords; a made-up account shows the same thing.

There is no security team, so no promised response time.

## Which versions get fixes

Nothing is released yet. Fixes go to `main` only.

## What counts as a vulnerability

Pages are hostile; the person who starts the browser is not. Vulnerabilities:

- A page escapes the sandbox, or reads files outside the folders opened to it.
- A page breaks memory safety, even if the sandbox holds.
- A page reads another origin's data, or another browser context's cookies or storage.
- A stored secret reaches a page's scripts, an agent, a log or a file, or is sent to a site it isn't bound to.
- A website takes control of the browser through `serve`.

Known limits, not vulnerabilities:

- A Linux that allows no sandbox, such as one older than 5.9. A line says so at each start; open only pages that you trust.
- All contexts of one browser share a process. Contexts that must not trust each other need separate browsers.
- `--no-sandbox` turns the sandbox off. Playwright passes it to every browser; Nosferatab ignores it from Playwright.
- A page that is slow or uses much memory. Report it as a bug.

A browser without a profile leaves one thing in your home folder: compiled copies of an app's long script files, for you alone
to read. `NOSFERATAB_COMPILED=0` turns that off. [Which files, where, and who takes no part](docs/compiled-scripts.md#what-a-run-leaves-behind).

[Sign-ins, secrets and the sandbox](docs/sign-ins.md) has the design and
[what it does not protect from](docs/sign-ins.md#7-what-this-does-not-protect-from).
