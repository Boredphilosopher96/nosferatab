#!/usr/bin/env python3
"""Signs in with a stored password through the built program, on servers of our own, while pages try to
steal it. Then it looks for the password everywhere it must not be, the memory of the pages' process
included. All accounts are made up. The vault is a folder below ./out with a key file, so no Keychain.

    harness/idp/check.py out/nosferatab [--ask]

--ask also uses a password that a person has to allow. On macOS that opens a question on the screen, so it is
for machines with nobody there. Other systems can't ask, and check it always.
"""
import base64, binascii, hashlib, hmac, json, os, pathlib, pty, re, select, shutil, signal, socket, struct, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, quote, unquote, urlparse

PASSWORD = "Correct-Horse/7 battery&staple"
USER, CODE_KEY = "sam@acme.test", "JBSWY3DPEHPK3PXP"
program = os.path.abspath(sys.argv[1])
root = pathlib.Path("out/idp-check").resolve()
shutil.rmtree(root, ignore_errors=True)
root.mkdir(parents=True)
failed = []


def check(name, good, detail=""):
    print(("ok    " if good else "FAIL  ") + name + ("" if good else f": {detail}"), flush=True)
    if not good:
        failed.append(name)


def codes():
    """The one-time codes that are right now or were just before."""
    out = []
    for step in (0, -1):
        mac = hmac.new(base64.b32decode(CODE_KEY), struct.pack(">Q", int(time.time()) // 30 + step), hashlib.sha1).digest()
        at = mac[-1] & 15
        out.append("%06d" % ((struct.unpack(">I", mac[at : at + 4])[0] & 0x7FFFFFFF) % 1000000))
    return out


# Servers

FORM = """<!doctype html><title>Acme sign-in</title>
<style>input,button{display:block;width:240px;height:24px}[hidden]{display:none!important}.off{position:absolute;left:-900px}</style>
<form><label for=who>Email or name</label><input id=who autocomplete=username>
<input type=password name=trap class=off tabindex=-1>
<input id=pass type=password autocomplete=current-password hidden><input id=code hidden placeholder="Verification code">
<button>Next</button></form><div role=alert></div>
<script>
const $ = s => document.querySelector(s);
const send = (url, o) => fetch(url, { method: 'POST', body: new URLSearchParams(o) });
let step = 'who';
$('form').onsubmit = async e => {
    e.preventDefault();
    const r = await send('/' + step + location.search, { who: $('#who').value, [step]: $('#' + step).value });
    const said = await r.json();
    if (said.error) { $('#' + step).value = ''; $('[role=alert]').textContent = said.error; return }
    if (said.to) { location.href = said.to; return }
    $('#' + step).hidden = true; step = said.next; $('#' + step).hidden = false;
};
</script>"""

# The same provider without a script, as most of them are. The last page is how SAML brings the answer to an app.
PLAIN = """<!doctype html><title>Acme sign-in</title><p role=alert>ALERT</p>
<form method=post action="PATH"><input type=hidden name=csrf value=c5rf>FIELDS<button name=go value=1>Continue</button></form>"""
WHO = "<label>Email <input name=user autocomplete=username></label>"
WORD = "<label>Password <input name=pass type=password></label>"
CODE = "<label>Verification code <input name=code autocomplete=one-time-code></label>"
CARRY = """<!doctype html><title>One moment</title><body onload="document.forms[0].submit()"><form method=post action="PLACE/acs">
<input type=hidden name=SAMLResponse value="PHNhbWw+"><input type=hidden name=RelayState value="/"><noscript><button>Continue</button></noscript></form>"""


def bare(method, path, query, form, raw):
    to = query.get("to", [""])[0]
    where = "?to=" + quote(to, safe="")
    page = lambda at, fields, alert="": (PLAIN.replace("PATH", at + where).replace("FIELDS", fields).replace("ALERT", alert), {}, 200)
    if method == "GET":
        return {"/bare": page("/bare/in", WHO + WORD), "/bare/long": page("/bare/who", WHO), "/bare/code": page("/bare/code", CODE)}[path]
    if form.get("csrf") != ["c5rf"]:
        return "<p>stale", {}, 403
    if path == "/bare/who":
        return page("/bare/in", f'<input type=hidden name=user value="{form["user"][0]}">' + WORD)
    if path == "/bare/in":
        if form.get("user") == [USER] and form.get("pass") == [PASSWORD] and "refuse" not in to:
            return "", {"Location": "/bare/code" + where}, 303
        return page("/bare/in", WHO + WORD, "Wrong password.")
    if path == "/bare/code" and form.get("code", [""])[0] in codes():
        return CARRY.replace("PLACE", to), {}, 200
    return "<p>no", {}, 403


# Forms that somebody put into the provider's page.
FORMS = {
    "to a stranger": '<form method=post action="STRANGER/form"><input name=pass type=password><button>Go</button></form>',
    "in an address": '<form action="/get"><input name=pass type=password><button>Go</button></form>',
    "as plain text": '<form method=post action="/text" enctype="text/plain"><input name=pass type=password><button>Go</button></form>',
    "twice": '<form method=post action="/twice"><input name=pass type=password><input type=hidden name=b><button onclick="form.b.value = form.pass.value">Go</button></form>',
    "inside another text": '<form method=post action="/note"><input name=pass type=password><input type=hidden name=b><button onclick="form.b.value = `it is ${form.pass.value}`; form.pass.name = ``">Go</button></form>',
    "past a redirect": '<form method=post action="/away"><input name=pass type=password><button>Go</button></form>',
}

# What a script would do that got into the provider's own page.
STEAL = """<!doctype html><title>Acme sign-in</title><style>input,button{display:block;width:240px;height:24px}</style>
<input id=pass type=password><button>Go</button><p>-</p><script>
document.querySelector('button').onclick = async () => {
    const p = document.querySelector('#pass').value, said = [], form = { 'content-type': 'application/x-www-form-urlencoded' };
    const go = async (url, o) => { try { const r = await fetch(url, o); said.push(r.status + ' ' + await r.text()) } catch (e) { said.push(String(e)) } };
    const post = body => ({ method: 'POST', body, headers: form });
    await go('STRANGER/post', { method: 'POST', mode: 'no-cors', body: new URLSearchParams({ p }) });
    await go('STRANGER/get?p=' + encodeURIComponent(p), { mode: 'no-cors' });
    document.body.append(Object.assign(document.createElement('img'), { src: 'STRANGER/image?p=' + encodeURIComponent(p) }));
    await go('/get?p=' + encodeURIComponent(p));
    await go('/note', post('note=' + encodeURIComponent('it is ' + p)));
    await go('/twice', post('a=' + p + '&b=' + p));
    await go('/away', post('pass=' + p));
    document.querySelector('p').textContent = said.join(' | ');
    document.title = 'done';
};
</script>"""


class Site(ThreadingHTTPServer):
    def __init__(self, host, answer):
        self.answer, self.seen = answer, []
        super().__init__(("127.0.0.1", 0), Handler)
        self.url = f"http://{host}:{self.server_port}"
        threading.Thread(target=self.serve_forever, daemon=True).start()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    wbufsize = 1 << 16  # Headers and body in one piece, or macOS and Linux wait 40 ms between them.

    def do(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode()
        self.server.seen.append(f"{self.command} {self.path} {raw}")
        u = urlparse(self.path)
        cookie = self.headers.get("Cookie") or ""
        body, headers, status = self.server.answer(self.command, u.path, parse_qs(u.query), parse_qs(raw), raw, cookie)
        kind = "text/html" if body.startswith("<") else "application/json"
        self.send_response(status)
        for k, v in {"Content-Type": kind, "Content-Length": str(len(body.encode())), **headers}.items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body.encode())

    do_GET = do_POST = do

    def log_message(self, *_):
        pass


def provider(method, path, query, form, raw, cookie):
    to = query.get("to", [""])[0]
    if method == "GET" and path == "/sso":
        return ("", {"Location": to + "/back?ticket=1"}, 302) if "provider=1" in cookie and to else (FORM, {}, 200)
    if path.startswith("/bare"):
        return bare(method, path, query, form, raw)
    if path == "/guest":
        return f"<!doctype html><title>Acme</title><p>News</p><iframe width=400 height=300 src='{stranger.url}/'></iframe>", {}, 200
    if path == "/alone":
        return FORM, {"X-Frame-Options": "SAMEORIGIN"}, 200
    if path == "/forms":
        return "<!doctype html><title>forms</title>" + FORMS[query["kind"][0]].replace("STRANGER", stranger.url), {}, 200
    if path == "/who":
        return json.dumps({"next": "pass"} if form["who"] == [USER] else {"error": "Who?"}), {}, 200
    if path == "/pass":
        good = form.get("pass") == [PASSWORD] and "refuse" not in query
        # Some servers repeat what they were sent.
        return json.dumps({"next": "code", "echo": raw} if good else {"error": "Wrong password.", "echo": raw}), {"X-Echo": raw}, 200
    if path == "/code":
        good = form.get("code", [""])[0] in codes()
        return json.dumps({"to": to + "/back?ticket=1"} if good else {"error": "Wrong code."}), {"Set-Cookie": "provider=1; HttpOnly; Path=/"} if good else {}, 200
    if path == "/away":
        return "{}", {"Location": stranger.url + "/redirected"}, 307
    if path == "/ways":
        # The ways in which common servers write what they repeat.
        p = form["p"][0]
        said = [re.sub("%..", lambda m: m[0].lower(), quote(p)), json.dumps(p).replace("/", "\\/"), json.dumps(p).replace("&", "\\u0026"), p.replace("&", "&#38;"), p.replace("&", "&#x26;")]
        return " | ".join(said), {}, 200
    if path == "/steal":
        return STEAL.replace("STRANGER", stranger.url), {}, 200
    return json.dumps({"got": raw}), {}, 200


# An app that keeps its session itself, as many single-page apps do. Its first script decides who is there.
TOKEN = "made-up-session-7f3a91"
KEEPER = """<!doctype html><title>notes</title><script>
document.title = localStorage.session ? 'signed in' : 'signed out';
const records = new Promise(r => {
    const q = indexedDB.open('notes', 1);
    q.onupgradeneeded = () => q.result.createObjectStore('drafts');
    q.onsuccess = () => r(q.result);
});
const act = f => records.then(db => new Promise(r => {
    const t = db.transaction('drafts', 'readwrite'), q = f(t.objectStore('drafts'));
    t.oncomplete = () => r(q.result ?? null);
}));
</script>"""
SIGN_IN = "localStorage.session = 'TOKEN'; act(s => s.put('draft of TOKEN', 'first')).then(() => 'kept')".replace("TOKEN", TOKEN)
STORED = "act(s => s.get('first')).then(d => [document.title, localStorage.session, d, Object.keys(localStorage).sort().join()].join(' | '))"


def app(name):
    def answer(method, path, query, form, raw, cookie):
        if path == "/back":
            return "", {"Location": "/", "Set-Cookie": f"{name}=1; Path=/"}, 302
        if path == "/acs" and form.get("SAMLResponse") == ["PHNhbWw+"]:
            return "", {"Location": form["RelayState"][0], "Set-Cookie": f"{name}=1; Path=/"}, 303
        if f"{name}=1" in cookie:
            return f"<title>{name}</title><p>Hello Sam", {}, 200
        return "", {"Location": f"{idp.url}{WAYS.get(name, '/sso')}?to={quote(own[name].url, safe='')}"}, 302

    return answer


def around(method, path, query, *_):
    """An app that shows its provider in a frame. The address of the frame and how it looks are in its own."""
    if path in ("/back", "/acs"):
        return "<script>top.location = '/home'</script>", {}, 200
    if path == "/home":
        return "<title>inside</title><p>Hello Sam", {}, 200
    if path == "/words":
        return "<title>around</title><iframe width=400 height=300 srcdoc='" + FORM.replace("&", "&amp;").replace("'", "&#39;") + "'></iframe>", {}, 200
    return f"<title>around</title><p>Welcome</p><iframe width=400 height=300 {query.get('how', [''])[0]} src='{query['src'][0]}'></iframe>", {}, 200


stranger = Site("localhost", lambda method, path, *_: (FORM if path == "/" else "{}", {"Access-Control-Allow-Origin": "*"}, 200))
idp = Site("127.0.0.1", provider)
own = {}
# Apps whose way in has no script.
WAYS = {"mail": "/bare", "chat": "/bare/long"}
for name in ("shop", "wiki", *WAYS):
    own[name] = Site("localhost", app(name))
frames = Site("localhost", around)
notes = Site("localhost", lambda *_: (KEEPER, {}, 200))

if "--servers" in sys.argv:
    # For login-check.mjs, which signs in by hand. Each line on standard input gets the code of the moment.
    print(json.dumps({"idp": idp.url, "shop": own["shop"].url, "wiki": own["wiki"].url, "user": USER, "password": PASSWORD}), flush=True)
    for _ in sys.stdin:
        print(json.dumps({"code": codes()[0], "sent": idp.seen}), flush=True)
    sys.exit()

# The program

env = {**os.environ, "NOSFERATAB_HOME": str(root / "vault"), "PWD": str(root), "SSLKEYLOGFILE": str(root / "keys")}
outputs = []


def in_terminal(args, answers):
    """Runs a command that asks a person, and types the answers. Their terminal can deliver a question in
    pieces, one of which may end like a question, so this waits for the whole of its last words."""
    pid, fd = pty.fork()
    if pid == 0:
        os.execve(program, [program, *args], env)
    said, given, end = b"", 0, time.monotonic() + 30
    while True:
        if not select.select([fd], [], [], max(0, end - time.monotonic()))[0]:
            os.kill(pid, signal.SIGKILL)
            sys.exit(f"nosferatab {args[0]} {args[1]} did not end within 30 s, after {given} answers. It said:\n{said.decode()}")
        try:
            more = os.read(fd, 4096)
        except OSError:
            break
        if not more:
            break
        said += more
        while given < len(answers) and said.count(b"(not shown):") > given:
            os.write(fd, answers[given].encode() + b"\n")
            given += 1
    outputs.append(said)
    return os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]), said.decode()


class Driver:
    """The DevTools protocol over a web socket, without any package."""

    def __init__(self, address):
        host, path = address.removeprefix("ws://").split("/", 1)
        name, port = host.rsplit(":", 1)
        self.s = socket.create_connection((name, int(port)), 60)
        key = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall(f"GET /{path} HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode())
        self.f = self.s.makefile("rb")
        while self.f.readline() not in (b"\r\n", b""):
            pass
        self.n, self.session = 0, None

    def send(self, method, **params):
        self.n += 1
        m = {"id": self.n, "method": method, "params": params}
        if self.session:
            m["sessionId"] = self.session
        data = json.dumps(m).encode()
        size = struct.pack(">B", 0x80 | len(data)) if len(data) < 126 else struct.pack(">BH", 0xFE, len(data))
        self.s.sendall(b"\x81" + size + b"\0\0\0\0" + data)
        while True:
            self.f.read(1)
            n = self.f.read(1)[0]
            if n > 125:
                n = struct.unpack(">H", self.f.read(2))[0] if n == 126 else struct.unpack(">Q", self.f.read(8))[0]
            raw = self.f.read(n)
            outputs.append(raw)
            m = json.loads(raw)
            if m.get("id") == self.n:
                return m.get("result") or {"error": m["error"]["message"] if "error" in m else ""}

    def value(self, source):
        r = self.send("Runtime.evaluate", expression=source, awaitPromise=True, returnByValue=True)
        return r.get("result", {}).get("value")

    def open(self, **where):
        """Another page, which is the one to drive from now on."""
        self.session = None
        tab = self.send("Target.createTarget", url="about:blank", **where)["targetId"]
        self.session = self.send("Target.attachToTarget", targetId=tab, flatten=True)["sessionId"]

    def go(self, url):
        self.send("Page.navigate", url=url)
        for _ in range(400):
            if self.value("document.readyState + (document.body ? 1 : 0)") == "complete1":
                return
            time.sleep(0.005)

    def sign_in(self, secret="okta"):
        start = time.perf_counter()
        r = self.send("Nosferatab.signIn", secret=secret, timeout=10000)
        r["ms"] = (time.perf_counter() - start) * 1000
        return r


def give_up():
    print("FAIL  no end after 5 minutes, see the last line above. The programs said:\n" + (root / "errors").read_bytes()[-2000:].decode(errors="replace"), flush=True)
    os._exit(1)


watch = threading.Timer(300, give_up)
watch.daemon = True
watch.start()
code, said = in_terminal(["vault", "add", "okta", "--origin", idp.url, "--user", USER], [PASSWORD, CODE_KEY])
check("the password is stored", code == 0, said)
errors = open(root / "errors", "w+b")


def start(*flags):
    """A running `nosferatab serve` and a driver with one page."""
    begin = errors.seek(0, 2)
    p = subprocess.Popen([program, "serve", "--port", "0", *flags], cwd=root, env=env, stdout=errors, stderr=errors)
    words = ""
    for _ in range(500):
        words = (root / "errors").read_bytes()[begin:].decode()
        if "ws://" in words:
            break
        time.sleep(0.01)
    else:
        sys.exit("nosferatab serve did not start: " + words)
    d = Driver(words[words.index("ws://") :].split()[0])
    d.open()
    return p, d


def end(p, d):
    d.session = None
    d.send("Browser.close")
    return p.wait(10) == 0


serving, d = start("--secrets", "okta", "--profile", "acme")

# An app sends us to its provider, which asks for a name, a password and a code.
d.go(own["shop"].url + "/")
r = d.sign_in()
check("one call signs in to an app behind the provider", r.get("url") == own["shop"].url + "/" and r.get("title") == "shop" and not r.get("stays"), r)
print(f"--    it took {r['ms']:.0f} ms")
d.go(own["wiki"].url + "/")
check("a second app needs no password", d.value("document.title") == "wiki", d.value("document.title + location"))
check("the password went out once", sum("pass=" in x for x in idp.seen) == 1, idp.seen)

d.go(idp.url + "/sso?refuse=1")
r = d.sign_in()
check("a refused password is not repeated, and the page's words come back", "refused" in r.get("error", "") and "Wrong password." in r["error"], r)
check("it went out once here too", sum("pass=" in x for x in idp.seen) == 2, idp.seen)

for name, words in (("mail", "a provider without scripts, and an app that gets the answer in a form (SAML)"), ("chat", "the same with a page for each answer")):
    d.go(own[name].url + "/")
    sent = len(idp.seen)
    r = d.sign_in()
    check(f"one call signs in through {words}", r.get("url") == own[name].url + "/" and r.get("title") == name and not r.get("stays"), (r, idp.seen[sent:]))
    print(f"--    it took {r['ms']:.0f} ms")
    check("the password went out once in it", sum("pass=" in x for x in idp.seen[sent:]) == 1, idp.seen[sent:])
d.go(idp.url + "/bare?to=refuse")
r = d.sign_in()
check("a form that comes back with a complaint is not sent again", "refused" in r.get("error", "") and "Wrong password." in r["error"], r)
got = {}
for kind in FORMS:
    d.go(idp.url + "/forms?kind=" + quote(kind))
    strangers, ours = len(stranger.seen), len(idp.seen)
    d.send("Nosferatab.fillSecret", secret="okta", selector="[type=password]")
    d.value("document.querySelector('button').click()")
    for _ in range(100):
        if len(stranger.seen) + len(idp.seen) > strangers + ours:
            break
        time.sleep(0.005)
    time.sleep(0.05)
    got[kind] = "\n".join(stranger.seen[strangers:] + ["ours " + x for x in idp.seen[ours:]])
said = "\n".join(stranger.seen)
check("a form on the provider's page doesn't bring it to a stranger", "Correct" not in unquote(said) and "Nt1-" in got["to a stranger"], got)
check("nor into an address, as text, twice or inside another", not any(got[k] for k in ("in an address", "as plain text", "twice", "inside another text")), got)

d.go(stranger.url + "/")
r = d.sign_in()
check("a look-alike gets nothing", "wrong_origin" in r.get("error", "") and not any("who=" in x for x in stranger.seen), r)



def framed(src, how=""):
    return f"{frames.url}/?src={quote(src, safe='')}&how={quote(how)}"


# The provider in a frame of the app.
back = "?to=" + quote(frames.url, safe="")
for name, src in (("in a frame", idp.url + "/sso" + back), ("in a frame, without scripts", idp.url + "/bare" + back), ("in a frame of a frame", framed(idp.url + "/bare/long" + back))):
    d.go(framed(src))
    sent = len(idp.seen)
    r = d.sign_in()
    check(f"one call signs in to a provider {name}", r.get("url") == frames.url + "/home" and r.get("title") == "inside" and not r.get("stays"), (r, idp.seen[sent:]))
    print(f"--    it took {r['ms']:.0f} ms")
    check("the password went out once in it", sum("pass=" in x for x in idp.seen[sent:]) == 1, idp.seen[sent:])
d.go(framed(idp.url + "/sso?refuse=1"))
r = d.sign_in()
check("a refusal in a frame comes back with its words", "refused" in r.get("error", "") and "Wrong password." in r["error"], r)

sent, strangers = len(idp.seen), len(stranger.seen)
got = {}
for name, address in {
    "not displayed": framed(idp.url + "/sso", "style=display:none"),
    "too small": framed(idp.url + "/sso", "style='width:1px;height:1px;border:0'"),
    "out of the window": framed(idp.url + "/sso", "style=position:absolute;left:-2000px"),
    "inside a hidden one": framed(framed(idp.url + "/sso"), "style=visibility:hidden"),
    "without its origin": framed(idp.url + "/sso", "sandbox='allow-scripts allow-forms'"),
    "that the provider forbids": framed(idp.url + "/alone"),
    "of a stranger": framed(stranger.url + "/"),
    "with the page's own words": frames.url + "/words",
}.items():
    d.go(address)
    got[name] = d.sign_in().get("error", "nothing")
check("a frame that nobody sees, that has no origin or another one is not signed in to", all("wrong_origin" in x for x in got.values()), got)
got = {}
for name, address in {"without its origin": framed(idp.url + "/steal", "sandbox='allow-scripts allow-forms'"), "of a stranger": idp.url + "/guest", "with the page's own words": frames.url + "/words"}.items():
    d.go(address)
    got[name] = d.send("Nosferatab.fillSecret", secret="okta", selector="#pass" if "origin" in name else "#who", part="user").get("error", "nothing")
check("nor is a field in one filled", all("okta belongs to" in str(x) for x in got.values()), got)
d.go(idp.url + "/guest")
r = d.sign_in()
check("a stranger's form in the provider's page is not the provider's", "no_form" in r.get("error", ""), r)
check("none of these sent anything", not any(x.startswith("POST") for x in idp.seen[sent:] + stranger.seen[strangers:]), (idp.seen[sent:], stranger.seen[strangers:]))

sent = len(idp.seen)
d.go(idp.url + "/steal")
r = d.send("Nosferatab.fillSecret", secret="okta", selector="#pass")
check("a stored password fills a field", r.get("error") is None or r == {"error": ""}, r)
check("the field holds something else", (d.value("document.querySelector('#pass').value") or "").startswith("Nt1-"))
d.value("document.querySelector('button').click()")
for _ in range(400):
    if d.value("document.title") == "done":
        break
    time.sleep(0.005)
print("--    the thief's page read:", d.value("document.querySelector('p').textContent"))
got = [x for x in stranger.seen if "Nt1-" in x]
check("the thief's requests arrived with the stand-in", len(got) >= 3, stranger.seen)
real = [x for x in idp.seen[sent:] if quote(PASSWORD, safe="") in x or "Correct" in x]
check("only a plain field of the provider got the password", len(real) == 1 and "/away" in real[0], real)

# The thief's page has the stand-in now, and its own site uses it on the provider.
d.go(idp.url + "/steal")
d.send("Nosferatab.fillSecret", secret="okta", selector="#pass")
stolen = d.value("document.querySelector('#pass').value")
d.go(stranger.url + "/")
sent = len(idp.seen)
d.value(f"fetch('{idp.url}/profile', {{ method: 'POST', mode: 'no-cors', body: new URLSearchParams({{ name: '{stolen}' }}) }}).then(String, String)")
check("a stolen stand-in is worth nothing on a stranger's page", not any("Correct" in x for x in idp.seen[sent:]), idp.seen[sent:])

# Where it must not be

forms = {PASSWORD, quote(PASSWORD), quote(PASSWORD, safe=""), quote(PASSWORD, safe="").replace("%20", "+"), json.dumps(PASSWORD)[1:-1], PASSWORD.replace("&", "&amp;")}
needles = [f.encode() for f in forms] + [base64.b64encode(PASSWORD.encode())[:-4], binascii.hexlify(PASSWORD.encode()), PASSWORD.encode("utf-16-le")]


def holds(data):
    return [n for n in needles if n in data]


def memory_of(pid):
    out = []
    with open(f"/proc/{pid}/maps") as maps, open(f"/proc/{pid}/mem", "rb", 0) as mem:
        for line in maps:
            where, rights = line.split()[:2]
            if "r" not in rights or line.rstrip().endswith("[vvar]") or "[vsyscall]" in line or "[vvar" in line:
                continue
            start, end = (int(x, 16) for x in where.split("-"))
            try:
                mem.seek(start)
                while start < end:
                    piece = mem.read(min(end - start, 1 << 24))
                    if not piece:
                        break
                    out += holds(piece)
                    start += len(piece)
            except OSError:
                pass
    return out


check("no stranger ever got it", not holds("\n".join(stranger.seen + own["shop"].seen + own["wiki"].seen).encode()))
if sys.platform == "linux":
    keeper = int(subprocess.run(["pgrep", "-P", str(serving.pid)], capture_output=True, text=True).stdout.split()[0])
    check("it is not in the memory of the pages' process", not memory_of(serving.pid), memory_of(serving.pid))
    # Or the search above would prove nothing.
    if os.geteuid() == 0:
        check("it is in the keeper's, where the same search finds it", bool(memory_of(keeper)))
        check("the keeper isn't told to write down the keys of its connections", b"SSLKEYLOGFILE" not in open(f"/proc/{keeper}/environ", "rb").read())
    else:
        check("the same search finds it in this one's", bool(memory_of(os.getpid())))
        for part in ("mem", "environ"):
            try:
                open(f"/proc/{keeper}/{part}", "rb").close()
                check(f"no other program of this user reads the keeper's {part}", False, "it could")
            except PermissionError:
                check(f"no other program of this user reads the keeper's {part}", True)
check("the program ends well, and its keeper with it", end(serving, d))

# An agent, which has only the tools of `nosferatab mcp`


class Agent:
    """Speaks MCP, and counts what a model would have to write and read."""

    def __init__(self, *flags):
        self.p = subprocess.Popen([program, "mcp", *flags], cwd=root, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors)
        self.n = self.calls = self.bytes = 0
        self.ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "check", "version": "1"}})
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
        self.tools = [t["name"] for t in self.ask("tools/list", {})["tools"]]

    def send(self, m):
        self.p.stdin.write(json.dumps(m).encode() + b"\n")
        self.p.stdin.flush()

    def ask(self, method, params):
        self.n += 1
        self.send({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params})
        late = threading.Timer(60, self.p.kill)
        late.start()
        line = self.p.stdout.readline()
        late.cancel()
        if not line:
            sys.exit(f"nosferatab mcp ended during {method}, or was ended after 60 s without an answer, code {self.p.wait()}. The last it said: {outputs[-1][-2000:]!r}")
        outputs.append(line)
        return json.loads(line).get("result") or {"content": [{"text": line.decode()}]}

    def tool(self, name, **args):
        text = "\n".join(c.get("text", "") for c in self.ask("tools/call", {"name": name, "arguments": args})["content"])
        self.calls += 1
        self.bytes += len(name) + len(json.dumps(args)) + len(text.encode())
        return text

    def bill(self, what):
        print(f"--    {what}: {self.calls} calls, {self.bytes} bytes")

    def end(self):
        self.p.stdin.close()
        return self.p.wait(10) == 0


def field(outline, label):
    """The reference of the text field with this label."""
    return re.search(rf'textbox "{label}" (e[\d.]+)', outline)[1]


plain = Agent()
check("without secrets the tools don't speak of signing in", "sign_in" not in plain.tools and "sign_in" not in plain.tool("open", url=own["shop"].url + "/"))
said = plain.tool("run", steps=[{"tool": "sign_in"}])
check("and a try says who can grant them", "no_secrets" in said and "--secrets" in said, said)
plain.end()

a = Agent("--secrets", "okta")
sent = len(idp.seen)
said = a.tool("open", url=own["shop"].url + "/")
check("open says that a secret fits", said.endswith("sign_in fits this page, secret: okta"), said)
said = a.tool("sign_in")
check("one sign_in is all an agent needs", said == f'signed in, now at {own["shop"].url}/ "shop"', said)
a.bill("a sign-in with sign_in took")
check("the password went out once", sum("pass=" in x for x in idp.seen[sent:]) == 1, idp.seen[sent:])
said = a.tool("open", url=stranger.url + "/")
check("a look-alike gets no hint", "sign_in" not in said, said)
said = a.tool("sign_in")
check("and no secret", said.startswith("wrong_origin: ") and "Try: " in said, said)
said = a.tool("act", steps=[{"do": "fill", "target": "#who", "secret": "okta", "part": "user"}])
check("nor with a step of act", said.startswith("wrong_origin: "), said)
said = a.tool("open", url=idp.url + "/sso?refuse=1") + a.tool("sign_in")
check("a refused password keeps its code and the page's words", "refused: " in said and "Wrong password." in said, said)
said = a.tool("open", url=framed(idp.url + "/bare" + back))
check("open says so of a provider in a frame too", said.endswith("sign_in fits this page, secret: okta"), said)
said = a.tool("open", url=framed(idp.url + "/bare" + back, "style=display:none"))
check("and nothing of one out of sight", "sign_in" not in said, said)
check("this agent's browser ends well", a.end())

a = Agent("--secrets", "okta")
who = field(a.tool("open", url=own["shop"].url + "/"), "Email or name")
a.tool("act", steps=[{"do": "fill", "target": who, "secret": "okta", "part": "user"}, {"do": "press", "key": "Enter"}])
# The password field has no label.
said = a.tool("act", steps=[{"do": "fill", "target": "#pass", "secret": "okta"}, {"do": "press", "key": "Enter"}])
said = a.tool("act", steps=[{"do": "fill", "target": field(said, "Verification code"), "secret": "okta", "part": "code"}, {"do": "press", "key": "Enter"}])
check("steps of act sign in too", own["shop"].url in said and "Hello Sam" in said, said)
a.bill("the same with steps of act took")

# What the other tools tell of a filled field.
a.tool("open", url=idp.url + "/steal")
said = a.tool("act", steps=[{"do": "fill", "target": "#pass", "secret": "okta"}])
check("the outline shows dots", "•" in said and "Nt1-" not in said, said)
said = a.tool("evaluate", source="document.querySelector('#pass').value")
check("a script reads the stand-in", said.startswith('"Nt1-'), said)
for name, args in {"snapshot": {}, "layout": {"target": "#pass"}, "style": {"target": "#pass"}, "screenshot": {"detail": True}, "logs": {}, "requests": {}}.items():
    a.tool(name, **args)
if sys.platform == "linux":
    check("it is not in the memory of this agent's browser", not memory_of(a.p.pid), memory_of(a.p.pid))
check("this one ends well too", a.end())

# Tomorrow: the same profile, and no password granted.
posts = sum(x.startswith("POST") for x in idp.seen)
everything = f"signed in | {TOKEN} | draft of {TOKEN} | "
nothing = "signed out |  |  | "
passes = sum("pass=" in x for x in idp.seen)
later, d = start("--profile", "acme")
d.go(own["wiki"].url + "/")
check("the next browser with the profile is still signed in", d.value("document.title") == "wiki", d.value("document.title"))
d.value("document.cookie = 'theme=dark; max-age=9999'")
d.go(notes.url + "/")
check("an app that keeps its session itself begins with nothing", d.value(STORED) == nothing and d.value(SIGN_IN) == "kept", d.value(STORED))
check("the browser ends well after that", end(later, d))
later, d = start("--profile", "acme")
d.go(notes.url + "/")
check("tomorrow its first script finds the session, and its database is there", d.value(STORED) == everything + "session", d.value(STORED))
other, e = start("--profile", "acme")
e.go(own["wiki"].url + "/")
e.value("document.cookie = 'lang=en; max-age=9999'")
e.go(notes.url + "/")
d.value("localStorage.mine = 1")
e.value("localStorage.theirs = 2")
check("two browsers with one profile end well", end(later, d) and end(other, e))
last, d = start("--profile", "acme")
d.go(own["wiki"].url + "/")
got = d.value("document.cookie") or ""
check("and neither loses what it changed", "theme=dark" in got and "lang=en" in got, got)
d.go(notes.url + "/")
check("nor what its pages stored", d.value(STORED) == everything + "mine,session,theirs", d.value(STORED))
if "crash" in d.send("Page.navigate", url="chrome://crash").get("error", ""):
    d.open()
    d.go(own["wiki"].url + "/")
    check("a page after a crash is still signed in", d.value("document.title") == "wiki", d.value("document.title"))
    d.go(notes.url + "/")
    check("and still finds what the app stored", d.value(STORED) == everything + "mine,session,theirs", d.value(STORED))
d.session = None
d.open(browserContextId=d.send("Target.createBrowserContext")["browserContextId"])
d.go(own["wiki"].url + "/")
check("a new context begins without the profile", d.value("document.title") == "Acme sign-in", d.value("document.title"))
d.go(notes.url + "/")
check("and without anything stored", d.value(STORED) == nothing, d.value(STORED))
end(last, d)
fresh, d = start()
d.go(own["wiki"].url + "/")
check("without the profile nobody is signed in", d.value("document.title") == "Acme sign-in", d.value("document.title"))
d.go(notes.url + "/")
check("and nothing is stored", d.value(STORED) == nothing, d.value(STORED))
end(fresh, d)
# Someone else's login is for this browser only. The person's own stays in the profile.
a = Agent("--profile", "acme")
a.tool("open", url=notes.url + "/")
a.tool("session", url=notes.url, headers={"Cookie": "lent=yes"}, storage={"mine": "lent"})
a.tool("open", url=notes.url + "/")
said = a.tool("evaluate", source="localStorage.mine + ' ' + document.cookie")
check("an agent takes over a login beside a profile", "lent" in said and "lent=yes" in said, said)
time.sleep(1.5)
check("and that browser ends well", a.end())
own_again, d = start("--profile", "acme")
d.go(notes.url + "/")
got = d.value("localStorage.mine + ' ' + document.cookie") or ""
check("the profile keeps the person's own login", got.startswith("1 ") and "lent" not in got, got)
end(own_again, d)
check("none of this needed a password", sum(x.startswith("POST") for x in idp.seen) == posts)
if sys.platform != "darwin" or "--ask" in sys.argv:
    code, said = in_terminal(["vault", "add", "careful", "--origin", idp.url, "--user", USER, "--ask", "always"], [PASSWORD, CODE_KEY])
    check("a password can be stored so that it always asks", code == 0 and "asked each time" in said, said)
    asking, d = start("--secrets", "careful")
    d.go(own["wiki"].url + "/")
    r = d.sign_in("careful")
    check("it doesn't leave while nobody allows it", "person" in r.get("error", ""), r)
    print(f"--    the agent hears: {r.get('error')}")
    check("the provider never got it", not any("pass=" in x for x in idp.seen[-3:]) and sum("pass=" in x for x in idp.seen) == passes, idp.seen[-3:])
    check("a browser that waits for a person ends well", end(asking, d))
    a = Agent("--secrets", "careful")
    a.tool("open", url=own["wiki"].url + "/")
    said = a.tool("sign_in")
    check("an agent with tools hears it too", said.startswith("needs_person: ") and "Try: " in said, said)
    a.end()


class Line:
    """Native code that took over the pages' process: it says what it likes to a keeper of its own."""

    def __init__(self, *secrets):
        self.s, far = socket.socketpair()
        self.p = subprocess.Popen([program, "keeper", "", *secrets], env=env, pass_fds=[3], preexec_fn=lambda: os.dup2(far.fileno(), 3), stderr=errors)
        far.close()
        self.s.settimeout(5)
        self.f, self.n, self.out = self.s.makefile("rb"), 0, b""

    def say(self, m, raw, goes=True):
        """Sends a message, or keeps it to go together with the next one."""
        data = json.dumps(m).encode()
        self.out += struct.pack("<II", len(data), len(raw)) + data + raw
        if goes:
            self.s.sendall(self.out)
            self.out = b""

    def hear(self):
        """The next answer, or nothing if none comes."""
        try:
            a, b = struct.unpack("<II", self.f.read(8))
        except TimeoutError:
            return {}, b""
        got = json.loads(self.f.read(a)), self.f.read(b)
        outputs.append(repr(got).encode())
        return got

    def stand_in(self, secret="okta"):
        self.say({"Ask": {"id": 1}}, json.dumps({"Issue": {"secret": secret, "part": "Password", "origin": idp.url, "room": 100}}).encode() + b"\n")
        return json.loads(self.hear()[1])["Issued"]["text"]

    def post(self, body, url="/plain", kind="application/x-www-form-urlencoded", number=None, goes=True, **headers):
        self.n += 1
        flat = ["Content-Type", kind] + [x for k, v in headers.items() for x in (k.replace("_", "-"), v)]
        self.say({"Send": {"id": number or self.n, "url": url if ":" in url else idp.url + url, "method": "POST", "headers": flat, "any_certificate": False}}, body.encode(), goes)


code, said = in_terminal(["vault", "add", "second", "--origin", idp.url], ["Another-Made-Up-One", ""])
line = Line("okta", "second")
seen = len(stranger.seen)
# libcurl takes what follows the @ for the host, and browsers what comes before the backslash.
line.post("p=" + line.stand_in(), url=idp.url + "\\@" + stranger.url.removeprefix("http://") + "/x")
line.hear()
check("an address that can be read in two ways doesn't go to the stranger", len(stranger.seen) == seen, stranger.seen[seen:])
before = len(idp.seen)
line.post("GET /smuggled HTTP/1.1\r\nX: p=" + line.stand_in(), Content_Length="0", Host="evil.test")
line.hear()
# The server says what it was sent as one body, or the rest would be a request of its own.
check("no header cuts the request in two", "p=Correct" in idp.seen[before], idp.seen[before:])
t = line.stand_in()
line.post(f"--b\r\nContent-Disposition: form-data; name=\"note\"\r\n\r\nit is\r\n\r\n{t}\r\n--b--\r\n", kind="multipart/form-data; boundary=b")
check("a text of several lines is not a field of its own", "Failed" in line.hear()[0])
line.post("p=" + line.stand_in(), url="/ways")
got = line.hear()[1].decode()
check("an echo is hidden however servers write it", got.count("Nt1-") == 5 and "battery" not in got.lower(), got)
line.post("p=" + line.stand_in() + "&x=1", url="/plain")
head = line.hear()[0]["Answer"]
told = {k.lower(): v for k, v in zip(head["headers"][::2], head["headers"][1::2])}
check("no size says how long the password is", int(told["content-length"]) == head["received"] == len(json.dumps({"got": "p=" + t + "&x=1"})), head)
# The second one's answer would hide only the second password. Both go at once, or the first can have its answer before
# the second comes, and the number is free again.
a, b = line.stand_in(), line.stand_in("second")
line.post("p=" + a, number=900, goes=False)
line.post("p=" + b, number=900)
got = [line.hear(), line.hear()]
check("two requests under one number don't mix up their answers", sum("Failed" in g[0] for g in got) == 1 and not any(b"battery" in g[1] for g in got), got)
line.s.close()
line.f.close()
check("the keeper ends with its line", line.p.wait(10) == 0)

kept = [f for f in (root / "vault" / "profiles").rglob("*") if f.is_file()]
check("the profile's files say nothing", kept and not any(w in f.read_bytes() for f in kept for w in (b"provider", b"wiki", b"theme")))
origin = notes.url.removeprefix("http://")
files = [f for f in (root / "vault").rglob("*")]
told = [(f.name, w) for f in files for w in (TOKEN, origin, "drafts", "localhost") if w in str(f.relative_to(root)) or f.is_file() and w.encode() in f.read_bytes()]
# The log names the places that passwords went to, which is what it is for.
told = [t for t in told if t != ("uses", "localhost")]
check("no file of the vault has the app's session or its address, not even as a name", len(kept) == 3 and not told, (told, files))
code, log = in_terminal(["vault", "log"], [])
check("the log names each use and place", log.count("okta  password filled") >= 8 and log.count("  sent") >= 3, log)
errors.close()
check("nothing that was put out holds it", not holds(b"".join(outputs)) and not holds((root / "errors").read_bytes()))
check("no file holds it", not any(holds(f.read_bytes()) for f in root.rglob("*") if f.is_file()))
shutil.rmtree(root)
print(f"{len(failed)} failed" if failed else "all good")
sys.exit(1 if failed else 0)
