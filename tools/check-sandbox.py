#!/usr/bin/env python3
"""Checks the sandbox of a built nosferatab from outside: what must work inside it, what must not, and
what it costs, on macOS and Linux. On macOS, sign it with tools/sign-mac.sh first. It writes only below ./out
and uses made-up files and no secrets. Only on GitHub's machines does it ask the Keychain, for a key that isn't there.

    tools/check-sandbox.py out/nosferatab [--online]

--online also opens https://example.com, for the certificate check inside the sandbox.
"""
import ctypes, hashlib, json, os, pathlib, plistlib, re, shutil, statistics, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, HTTPServer

program = os.path.abspath(sys.argv[1])
is_mac = sys.platform == "darwin"
root = pathlib.Path("out/sandbox-check").resolve()
# The sandbox leaves /tmp and $TMPDIR open, so nothing below them could show that a folder is closed.
if root.is_relative_to("/private/tmp") or root.is_relative_to("/tmp"):
    sys.exit("check-sandbox: this checkout is below /tmp, which the sandbox leaves open. Run it from another folder.")
shutil.rmtree(root, ignore_errors=True)
work, outside = root / "work", root / "outside"
work.mkdir(parents=True)
# In the working folder on purpose, which pages may read.
home = work / "home"
outside.mkdir()
# One of its own, because the checkout itself can be below the usual one.
(root / "tmp").mkdir()
os.environ["TMPDIR"] = str(root / "tmp")
failed = []


def check(name, good, detail=""):
    print(("ok    " if good else "FAIL  ") + name + ("" if good else f": {detail}"))
    if not good:
        failed.append(name)


class Agent:
    """Speaks MCP with `nosferatab mcp`, started in the working folder."""

    def __init__(self, *flags):
        self.p = subprocess.Popen([program, "mcp", *flags], cwd=work, env={**os.environ, "PWD": str(work), "NOSFERATAB_HOME": str(home)}, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.n = 0
        self.ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "check", "version": "1"}})
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def send(self, m):
        self.p.stdin.write(json.dumps(m) + "\n")
        self.p.stdin.flush()

    def ask(self, method, params):
        self.n += 1
        self.send({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params})
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise SystemExit(f"nosferatab ended during {method}, code {self.p.wait()}")
            m = json.loads(line)
            if m.get("id") == self.n:
                return m.get("result") or {"isError": True, "content": [{"type": "text", "text": json.dumps(m.get("error"))}]}

    def tool(self, name, **args):
        """The words of the answer, and whether it worked."""
        r = self.ask("tools/call", {"name": name, "arguments": args})
        return " ".join(c.get("text", "") for c in r["content"]), not r.get("isError")

    def end(self):
        self.p.stdin.close()
        return self.p.wait(10)


class Site(BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<title>served</title><p>hello"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


server = HTTPServer(("127.0.0.1", 0), Site)
threading.Thread(target=server.serve_forever, daemon=True).start()

class Driver:
    """Speaks the DevTools protocol over a pipe, started with the flags that matter here as Playwright starts it."""

    def __init__(self, *flags):
        self.said = open(root / "driver.txt", "w+")
        ours, theirs = os.pipe(), os.pipe()
        # The shell gives them the numbers 3 and 4.
        command = f'exec "$0" "$@" 3<&{theirs[0]} 4>&{ours[1]}'
        self.p = subprocess.Popen(["bash", "-c", command, program, "--headless", "--no-sandbox", "--remote-debugging-pipe", *flags], cwd=work, env={**os.environ, "PWD": str(work), "NOSFERATAB_HOME": str(home)}, pass_fds=(theirs[0], ours[1]), stderr=self.said)
        os.close(theirs[0])
        os.close(ours[1])
        self.read, self.write = os.fdopen(ours[0], "rb"), os.fdopen(theirs[1], "wb")
        self.n = 0
        self.rest = b""

    def next(self):
        while b"\0" not in self.rest:
            more = self.read.read1(1 << 16)
            if not more:
                raise SystemExit(f"nosferatab ended under a driver, code {self.p.wait()}")
            self.rest += more
        line, self.rest = self.rest.split(b"\0", 1)
        return json.loads(line)

    def ask(self, method, session=None, **params):
        self.n += 1
        self.write.write(json.dumps({"id": self.n, "method": method, "params": params} | ({"sessionId": session} if session else {})).encode() + b"\0")
        self.write.flush()
        while True:
            m = self.next()
            if m.get("id") == self.n:
                return m.get("result", m)

    def download(self, session, name):
        """How it ended, the GUID and the path that was told."""
        self.ask("Runtime.evaluate", session, expression=f"document.body.append(Object.assign(document.createElement('a'), {{ download: {json.dumps(name)}, href: 'data:text/plain,new' }})); document.querySelector('a:last-of-type').click()")
        while True:
            m = self.next()
            if m.get("method") == "Browser.downloadProgress" and m["params"]["state"] != "inProgress":
                p = m["params"]
                return p["state"], p["guid"], pathlib.Path(p.get("filePath", "/none"))

    def page(self, folder):
        """An empty page whose downloads go to `folder`, in the way that Playwright wants them."""
        self.ask("Browser.setDownloadBehavior", behavior="allowAndName", downloadPath=str(folder), eventsEnabled=True)
        return self.ask("Target.attachToTarget", targetId=self.ask("Target.createTarget", url="about:blank")["targetId"], flatten=True)["sessionId"]

    def end(self):
        self.write.close()
        code = self.p.wait(10)
        self.said.seek(0)
        self.words = self.said.read()
        return code


(outside / "private.html").write_text("<title>private</title>")
(work / "page.html").write_text(
    "<title>page</title><style>body{font:20px system-ui}h1{font-family:Georgia}div{width:50px;height:50px;background:red}"
    "@keyframes m{to{transform:translateX(200px)}}div{animation:m 1s infinite}</style><h1>Text</h1><p>Text<div></div>"
)

a = Agent()
said, good = a.tool("open", url="page.html")
check("a page in the working folder opens", good, said)
# Long enough for V8's compilers.
said, good = a.tool("evaluate", source="let s = 0; for (let i = 0; i < 3e7; i++) s = (s + i * 7) % 1000003; s")
check("compiled JavaScript runs", good and said.strip().isdigit(), said)
said, good = a.tool("evaluate", source="""(() => {
  const g = document.createElement('canvas').getContext('webgl');
  if (!g) return 'no context';
  g.clearColor(0, 1, 0, 1);
  g.clear(g.COLOR_BUFFER_BIT);
  const p = g.createProgram();
  const texts = ['void main() { gl_Position = vec4(0, 0, 0, 1); gl_PointSize = 9.0; }', 'void main() { gl_FragColor = vec4(0, 0, 1, 1); }'];
  for (const [i, kind] of [g.VERTEX_SHADER, g.FRAGMENT_SHADER].entries()) {
    const s = g.createShader(kind);
    g.shaderSource(s, texts[i]);
    g.compileShader(s);
    g.attachShader(p, s);
  }
  g.linkProgram(p);
  g.useProgram(p);
  g.drawArrays(g.POINTS, 0, 1);
  const c = new Uint8Array(8);
  g.readPixels(150, 75, 1, 1, g.RGBA, g.UNSIGNED_BYTE, c);
  g.readPixels(0, 0, 1, 1, g.RGBA, g.UNSIGNED_BYTE, c.subarray(4));
  return `${c}`;
})()""")
check("WebGL draws", good and "0,0,255,255,0,255,0,255" in said, said)
said, good = a.tool("screenshot", path="shot.png")
check("a screenshot is written", good and (work / "shot.png").exists(), said)
said, good = a.tool("screenshot", path="shot.png")
check("and written over", good, said)
said, good = a.tool("video", path="clip.mp4")
a.tool("advance", ms=500)
said2, good2 = a.tool("video")
check("a recording is written", good and good2 and (work / "clip.mp4").exists(), f"{said} {said2}")
if is_mac:
    # Reading one back takes another part of the system than writing it.
    said, good = a.tool("video", path="clip.mp4", baseline="clip.mp4")
    check("a recording is read back", good, said)
said, good = a.tool("open", url=f"http://127.0.0.1:{server.server_port}/")
check("a local server is reached", good and "served" in said, said)
if "--online" in sys.argv:
    said, good = a.tool("open", url="https://example.com/")
    check("a public server's certificate is accepted", good, said)

# A repository of its own, so that the one around ./out doesn't count.
(work / ".git").mkdir()
d = Driver()
saved = work / "saved"
session = d.page(saved)
state, guid, path = d.download(session, "page.sh")
check("a download is saved under its number, as Playwright asks", state == "completed" and path == saved / guid and path.read_text() == "new", f"{state} {path}")
d.ask("Browser.setDownloadBehavior", behavior="allow", downloadPath=str(saved), eventsEnabled=True)
state, guid, path = d.download(session, "new.csv")
check("or under its own name", state == "completed" and path == saved / "new.csv" and path.read_text() == "new", f"{state} {path}")
for name, was in [("package.json", None), ("code.sh", None), ("old.csv", "old"), ("old.js", "old"), ("macros.xls", None)]:
    if was:
        (saved / name).write_text(was)
    state, guid, path = d.download(session, name)
    now = (saved / name).read_text() if (saved / name).exists() else None
    check(f"a download can't {'replace' if was else 'make'} {name}, and is kept under its number", state == "completed" and path == saved / guid and path.read_text() == "new" and now == was, f"{state} {path} {now}")
d.ask("Browser.setDownloadBehavior", behavior="allowAndName", downloadPath=str(outside), eventsEnabled=True)
state, guid, path = d.download(session, "a.csv")
check("no download is saved elsewhere", state == "canceled" and not (outside / guid).exists() and not (outside / f"{guid}.crdownload").exists(), f"{state} {path}")
if is_mac:
    # Nobody who follows the rules makes a link, so this tries rules of the same shape by themselves.
    here = f'(subpath "{work}")'
    rule = f"""(version 1)(allow default)(deny file-write*)
(allow file-read* file-write-create file-write-data file-write-mode file-write-unlink (require-all {here} (regex #"\\.(txt|csv)$") (require-not (vnode-type SYMLINK))))
(allow file-write-create (require-all {here} (vnode-type DIRECTORY)))"""
    made = subprocess.run(["sandbox-exec", "-p", rule, "bash", "-c", "echo a > plain.txt; mkdir folder; mv plain.txt moved.csv; ln -s /etc link.csv"], cwd=work, capture_output=True, text=True)
    check("the rule against links stops only links", (work / "moved.csv").is_file() and (work / "folder").is_dir() and not (work / "link.csv").is_symlink(), made.stderr)
check("and it ends well under a driver", d.end() == 0, d.words)
check("the log says why", "a download was not saved: can't write in" in d.words and "--files=DIR" in d.words, d.words)
# As with `outputDir: '../outside/results'` in a repository that holds more than the working folder.
(work / ".git").rename(root / ".git")
d = Driver()
results = outside / "results"
session = d.page(results)
state, guid, path = d.download(session, "a.sh")
check("a download is saved in the rest of the repository", state == "completed" and path == results / guid and path.read_text() == "new", f"{state} {path}")
d.ask("Browser.setDownloadBehavior", behavior="allowAndName", downloadPath=str(root / ".git" / "index.lock"), eventsEnabled=True)
state, guid, path = d.download(session, "a.csv")
check("but nothing in git's own folder", state == "canceled" and not list((root / ".git").iterdir()), f"{state} {path}")
d.ask("Browser.setDownloadBehavior", behavior="allow", downloadPath=str(results), eventsEnabled=True)
state, guid, path = d.download(session, "b.csv")
check("and only under its number", path == results / guid and not (results / "b.csv").exists(), f"{state} {path}")
d.ask("Page.navigate", session, url=(outside / "private.html").as_uri())
title = d.ask("Runtime.evaluate", session, expression="document.title").get("result", {}).get("value")
check("and nothing there can be read", title != "private", title)
d.end()
shutil.rmtree(results, ignore_errors=True)
(root / ".git").rename(work / ".git")
d = Driver(f"--files={results}")
state, guid, path = d.download(d.page(results), "a.sh")
check("or in a folder that --files names and that isn't there yet", state == "completed" and path == results / guid, f"{state} {path}")
d.end()

if is_mac:
    # Only tools/sign-mac.sh closes the loader.
    signature = subprocess.run(["codesign", "--display", "--verbose=4", program], capture_output=True, text=True).stderr
    if re.search(r"flags=\S*\bruntime\b", signature):
        given_up = subprocess.run(["codesign", "--display", "--entitlements", "-", "--xml", program], capture_output=True).stdout
        given_up = plistlib.loads(given_up) if given_up else {}
        check("the signature gives up only what V8's compiler needs", given_up == {"com.apple.security.cs.allow-jit": True}, given_up)
        # Without System Integrity Protection macOS lets everybody give the loader orders, whatever a
        # program's signature says. Any other answer, or none, counts as protected.
        protection = subprocess.run(["csrutil", "status"], capture_output=True, text=True).stdout.strip()
        if re.search(r"status: disabled\b", protection):
            print(f"--    not tried whether the loader takes orders from outside, because this Mac allows them for all programs: {protection}")
        else:
            # The loader prints this for a program that accepts orders from its environment. Those could
            # also name a library to load.
            r = subprocess.run([program, "--version"], env={**os.environ, "DYLD_PRINT_LIBRARIES": "1"}, capture_output=True, text=True)
            check("the loader takes no orders from outside", r.returncode == 0 and "dyld" not in r.stderr, f"{protection} {r.stderr[:200]}")
    else:
        check("the loader takes no orders from outside", False, "the program isn't signed for that; run tools/sign-mac.sh on it first")

said, good = a.tool("open", url=str(outside / "private.html"))
check("a file elsewhere stays closed", not good, said)
said, good = a.tool("open", url="/private/etc/zshrc" if is_mac else "/etc/shadow")
check("a file of the system that nothing needs stays closed", not good, said)
said, good = a.tool("open", url=str([*home.glob("rules/*"), home][0]))
check("nosferatab's own folder is closed, also to the first start, which makes it", not good, said)
a.tool("open", url="page.html")
for name, path in [("elsewhere", outside / "shot.png"), ("with another ending", work / "package.json")]:
    said, good = a.tool("screenshot", path=str(path))
    check(f"nothing is written {name}", not good and not path.exists(), said)
check("it ends well", a.end() == 0)
b = Agent("--files", str(outside))
said, good = b.tool("open", url=str(outside / "private.html"))
check("--files opens a folder", good, said)
b.end()

if not is_mac:
    # What code in the process could try, and scripts can't.
    trial, guard = root / "trial", pathlib.Path(__file__).resolve().parent.parent / "native/guard"
    (trial / "closed").mkdir(parents=True)
    (trial / "a.txt").write_text("a")
    (trial / "closed/key").write_text("k")
    (trial / "link").symlink_to("closed/key")
    subprocess.run(["clang", "-O2", "-Wall", "-Wextra", "-Werror", guard / "wall_check.c", guard / "nt_wall.c", "-lpthread", "-o", root / "wall_check"], check=True)
    r = subprocess.run([root / "wall_check"], cwd=trial, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=20)
    check("code that took over the process doesn't get out", r.returncode == 0 and r.stdout == "held\n", r.stdout + r.stderr)

(work / "blank.html").write_text("")


def capture(*flags, page="blank.html"):
    return subprocess.run([program, "capture", page, "--out", "shots", *flags], cwd=work, env={**os.environ, "PWD": str(work), "NOSFERATAB_HOME": str(home)}, capture_output=True, text=True)


# Somebody who set nothing. On macOS this keeps the translated rules in the system's folder for caches, which
# no variable can move, so it runs only on GitHub's machines and never on a person's Mac.
if not is_mac or os.environ.get("GITHUB_ACTIONS") == "true":
    person = work / "person"
    person.mkdir()
    plain = {k: v for k, v in os.environ.items() if k not in ("NOSFERATAB_HOME", "XDG_DATA_HOME")} | {"PWD": str(work), "HOME": str(person)}

    def start(page="blank.html", **more):
        return subprocess.run([program, "capture", page, "--out", "shots"], cwd=work, env=plain | more, capture_output=True, text=True)

    cache = pathlib.Path(subprocess.run(["getconf", "DARWIN_USER_CACHE_DIR"], capture_output=True, text=True).stdout.strip() if is_mac else work).resolve() / "nosferatab-rules"
    r = start(NOSFERATAB_COMPILED="0")
    check("without a profile it runs", r.returncode == 0, r.stderr)
    check("and leaves nothing among a person's own files if it may keep no compiled code", not list(person.iterdir()), list(person.rglob("*")))
    r = start()
    check("it runs when it may, too", r.returncode == 0, r.stderr)
    data = person / ("Library/Application Support" if is_mac else ".local/share") / "nosferatab"
    kept = data / "compiled"
    others = [f for f in person.rglob("*") if f not in kept.parents and f != kept and kept not in f.parents]
    check("and then leaves only a folder for compiled code", not others, others)
    open_to = [(str(f), oct(f.lstat().st_mode)) for f in [kept, *kept.rglob("*")] if f.exists() and f.lstat().st_mode & 0o077]
    check("that nobody else can read", not open_to, open_to)
    if is_mac:
        def state():
            return {f.name: (oct(f.lstat().st_mode), f.lstat().st_mtime_ns) for f in cache.iterdir()}

        first = state()
        check("the translated rules are in the system's folder for caches, for nobody else", oct(cache.stat().st_mode)[-3:] == "700" and first and all(m[0] == "0o100600" for m in first.values()), first)
        check("the next start uses them", start().returncode == 0 and state() == first, state())
        rules = next(cache.iterdir())
        r = start(str(rules))
        check("a page there can't be read, though capture opens the folder of its page", r.returncode != 0, r.stderr)
        good = rules.read_bytes()
        # Good rules that somebody else could have put there.
        for how in ("readable by others", "a link", "with a second name"):
            twin = work / "twin"
            twin.unlink(missing_ok=True)
            if how == "readable by others":
                rules.chmod(0o644)
            elif how == "a link":
                twin.write_bytes(good)
                twin.chmod(0o600)
                rules.unlink()
                rules.symlink_to(twin)
            else:
                os.link(rules, twin)
            before = rules.lstat().st_ino
            r = start()
            check(f"rules that are {how} are not used but made anew", r.returncode == 0 and rules.lstat().st_ino != before and state()[rules.name][0] == "0o100600" and rules.lstat().st_nlink == 1, f"{r.stderr} {state()}")
        cache.chmod(0o755)
        before = state()
        r = start()
        check("in a folder that others can open they are left alone, and it starts", r.returncode == 0 and state() == before, f"{r.stderr} {state()}")
        shutil.rmtree(cache)
        check("and it starts after the folder was deleted", start().returncode == 0 and cache.exists())
        shutil.rmtree(cache)

# Without NOSFERATAB_HOME the key is in the login Keychain. This only asks for one that isn't there, and still
# never runs on a person's Mac.
if is_mac and os.environ.get("GITHUB_ACTIONS") == "true":
    def ask_for_key(program):
        r = subprocess.run([program, "vault", "list"], cwd=work, env=plain, capture_output=True, text=True, timeout=60)
        return r.stdout + r.stderr

    said = ask_for_key(program)
    check("a signed program may ask the Keychain", said and "may not use the Keychain" not in said, said)
    weak, exceptions = work / "weak", work / "exceptions.plist"
    for name in ("disable-library-validation", "allow-dyld-environment-variables"):
        shutil.copy2(program, weak)
        exceptions.write_bytes(plistlib.dumps({"com.apple.security.cs.allow-jit": True, f"com.apple.security.cs.{name}": True}))
        subprocess.run(["codesign", "--force", "--sign", "-", "--options", "runtime", "--entitlements", exceptions, weak], check=True, capture_output=True)
        said = ask_for_key(weak)
        check(f"one signed with {name} may not", "may not use the Keychain" in said, said)
    weak.unlink()

if is_mac:
    kept = list((home / "rules").iterdir())
    check("the translated rules are kept", bool(kept))
    c = Agent()
    said, good = c.tool("open", url=str(kept[0]))
    check("pages can't reach them", not good, said)
    said, good = c.tool("screenshot", path=str(home / "rules" / "x.png"))
    check("nor write beside them", not good and not (home / "rules" / "x.png").exists(), said)
    said, good = c.tool("screenshot", path="shot.png")
    check("while the folder around it stays open", good, said)
    c.end()
    # Bytes that are damaged, and ones that only the system can tell are wrong.
    wrong = b"no rules at all" * 9
    for name, bytes in [("damaged", b"x" * 99), ("refused", hashlib.sha256(wrong).digest() + wrong)]:
        for f in kept:
            f.write_bytes(bytes)
        r = capture(page=str(outside / "private.html"))
        d = Agent()
        said, good = d.tool("open", url=str(outside / "private.html"))
        d.end()
        check(f"with {name} rules it still enters the sandbox", r.returncode == 0 and not good, f"{r.stderr} {said}")
        check(f"and replaces the {name} ones", any(f.read_bytes() != bytes for f in kept))
times = {"with": [], "without": []}
for _ in range(25):
    for kind, flags in [("with", []), ("without", ["--no-sandbox"])]:
        start = time.perf_counter()
        r = capture(*flags)
        times[kind].append((time.perf_counter() - start) * 1000)
        if r.returncode:
            check(f"capture {kind} the sandbox", False, r.stderr)
            sys.exit(1)
on, off = (statistics.median(times[k]) for k in ("with", "without"))
print(f"blank page, median of 25: {on:.2f} ms with the sandbox, {off:.2f} ms without, so it costs {on - off:.2f} ms")
print("fastest: %.2f and %.2f ms" % (min(times["with"]), min(times["without"])))
if is_mac:
    # What a start costs when the system has to translate the rules, as after an update.
    rules = home / "rules"
    cold = []
    for _ in range(5):
        shutil.rmtree(rules)
        start = time.perf_counter()
        good = capture().returncode == 0 and good
        cold.append((time.perf_counter() - start) * 1000)
    # Whether fewer or simpler rules would do instead of a file.
    lib = ctypes.CDLL("/usr/lib/libsandbox.1.dylib")
    lib.sandbox_compile_string.restype = ctypes.c_void_p
    lib.sandbox_compile_string.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_void_p]
    lib.sandbox_free_profile.argtypes = [ctypes.c_void_p]
    sizes = {"one rule": "", "100 folders": "".join(f'(allow file-read* (subpath "/a/{i}"))' for i in range(100)), "20 services": "".join(f'(allow mach-lookup (global-name "a.{i}"))' for i in range(20)),
             "one pattern": '(allow file-read* (regex #"\\.(png|jpg|jpeg|mp4)(\\.blood-tmp-[0-9]+-[0-9]+)?$"))'}
    for name, rules_text in sizes.items():
        took = []
        for _ in range(9):
            t = time.perf_counter()
            made = lib.sandbox_compile_string(f"(version 1)(deny default){rules_text}".encode(), None, None)
            took.append((time.perf_counter() - t) * 1000)
            if made:
                lib.sandbox_free_profile(made)
        print(f"    translating {name}: {statistics.median(took):.2f} ms{'' if made else ', refused'}")
    print(f"with rules that are not translated yet: {statistics.median(cold):.2f} ms; kept: {', '.join(f'{p.stat().st_size} bytes' for p in rules.iterdir())}")
shutil.rmtree(root)
sys.exit(1 if failed else 0)
