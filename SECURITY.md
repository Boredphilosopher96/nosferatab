# Security

## Reporting a problem

**Please don't open a public issue.** Use [Report a vulnerability](https://github.com/Boredphilosopher96/nosferatab/security/advisories/new)
on the Security tab. Only the maintainer sees it.

Useful in a report: the page or input that triggers it, the commit you built, the output of `nosferatab doctor`, and what an
attacker gains. Never include real passwords. A made-up account shows the same thing.

This is a young project without a security team, so there is no promised response time.

## Which versions get fixes

Nothing is released yet. Fixes go to `main` only, so update and build again.

## What we count as a vulnerability

Pages are hostile, and the person who starts the browser is not. So these are vulnerabilities:

- A page that escapes the macOS sandbox, or reads files outside the folders that were opened to it.
- A page that breaks memory safety, even if the sandbox holds.
- A page that reads another origin's data, or another browser context's cookies or storage.
- A stored secret that reaches a page's scripts, an agent, a log or a file, or that is sent to a site it isn't bound to.
- A website that takes control of the browser through `serve`.

These are known limits, not vulnerabilities:

- Linux builds have no sandbox. They are for development and tests, so don't open pages there that you don't trust.
- All contexts of one browser share a process. Contexts that must not trust each other need browsers of their own.
- `--no-sandbox` turns the sandbox off, and Playwright passes it to every browser. Nosferatab ignores it from Playwright.
- A page that is slow or takes much memory. Please report it as a bug.

[Sign-ins, secrets and the sandbox](docs/sign-ins.md) has the design and the full list of
[what it does not protect from](docs/sign-ins.md#7-what-this-does-not-protect-from).
