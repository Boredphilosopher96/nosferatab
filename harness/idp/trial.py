#!/usr/bin/env python3
"""Tries the real Keychain and Touch ID, which no other check here does. It is for a person at a Mac, who
types a password that they made up for it, and answers what macOS asks.

    tools/build.sh && tools/sign-mac.sh out/nosferatab
    harness/idp/trial.py out/nosferatab            # about two minutes, and removes everything at the end
    harness/idp/trial.py out/nosferatab --remove   # after a trial that was stopped

It stops before anything happens if nosferatab already keeps something for you.
"""

import getpass
import json
import os
import pathlib
import shutil
import subprocess
import sys
import threading
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

program = os.path.abspath(sys.argv[1])
is_mac = sys.platform == "darwin"
env = {k: v for k, v in os.environ.items() if k != "NOSFERATAB_HOME"}
above = pathlib.Path.home() / "Library/Application Support" if is_mac else pathlib.Path(env.get("XDG_DATA_HOME") or pathlib.Path.home() / ".local/share")
folder = above / "nosferatab"
OURS = ["vault", "uses", "uses.old"]
NAME = "trial"


def key_exists():
    """Looks for the item without reading what is in it, so macOS asks nothing."""
    return is_mac and subprocess.run(["security", "find-generic-password", "-s", "nosferatab", "-a", "vault"], capture_output=True).returncode == 0


def remove():
    for name in OURS + ([] if is_mac else ["key"]):
        (folder / name).unlink(missing_ok=True)
    if is_mac:
        # The sandbox rules that starts without NOSFERATAB_HOME keep, see docs/sign-ins.md.
        cache = subprocess.run(["getconf", "DARWIN_USER_CACHE_DIR"], capture_output=True, text=True).stdout.strip()
        if cache:
            shutil.rmtree(pathlib.Path(cache) / "nosferatab-rules", ignore_errors=True)
    if key_exists():
        subprocess.run(["security", "delete-generic-password", "-s", "nosferatab", "-a", "vault"], capture_output=True)
    left = [n for n in OURS if (folder / n).exists()] + (["the key in the Keychain"] if key_exists() else [])
    print(f"Still there: {', '.join(left)}" if left else "Removed: the password, the log and the key in the Keychain.")
    return not left


if "--remove" in sys.argv:
    sys.exit(0 if remove() else 1)
if key_exists() or (folder / "vault").exists():
    sys.exit("nosferatab already keeps something for you, so this stops before touching it. If it is from an earlier trial, run this with --remove.")

got = []


class Site(BaseHTTPRequestHandler):
    def do_GET(self):
        self.say('<title>Trial</title><form onsubmit="event.preventDefault(); fetch(\'/in\', { method: \'POST\', body: new URLSearchParams(new FormData(this)) }).then(() => { document.title = \'Inside\'; this.remove(); })">'
                 '<input name=user autocomplete=username aria-label=User><input name=password type=password aria-label=Password><button>Sign in</button></form>')

    def do_POST(self):
        got.append(urllib.parse.parse_qs(self.rfile.read(int(self.headers["Content-Length"])).decode()).get("password", [""])[0])
        self.say("ok")

    def say(self, text):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(text)))
        self.end_headers()
        self.wfile.write(text.encode())

    def log_message(self, *_):
        pass


site = ThreadingHTTPServer(("127.0.0.1", 0), Site)
threading.Thread(target=site.serve_forever, daemon=True).start()
address = f"http://127.0.0.1:{site.server_port}"


def sign_in():
    p = subprocess.Popen([program, "mcp", "--secrets", NAME], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def ask(n, method, params):
        p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": n, "method": method, "params": params}) + "\n")
        p.stdin.flush()
        return json.loads(p.stdout.readline() or "{}")

    # A person has a minute to answer macOS. After three, something is wrong, and nothing waits for ever.
    late = threading.Timer(180, p.kill)
    late.start()
    ask(1, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "trial", "version": "1"}})
    p.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n')
    ask(2, "tools/call", {"name": "open", "arguments": {"url": address}})
    said = ask(3, "tools/call", {"name": "sign_in", "arguments": {}})
    p.stdin.close()
    p.wait(20)
    late.cancel()
    return " ".join(c.get("text", "") for c in said.get("result", {}).get("content", [])) or json.dumps(said)


answers = []


def note(question):
    answers.append((question, input(f"    {question} ").strip()))


good = False
try:
    print("1. Make up a password and type it twice, first for nosferatab and then here. Never a real one.")
    print("   At \"Key for one-time codes\", press Enter. macOS should ask nothing yet.\n")
    if subprocess.run([program, "vault", "add", NAME, "--origin", address, "--user", "trial", "--ask", "always"], env=env).returncode:
        sys.exit("The vault did not take it.")
    made_up = getpass.getpass("    The same password once more, for this script to compare: ")
    note("Did macOS ask anything up to here, and what?")
    print("\n2. An agent signs in. macOS should ask for your fingerprint or password, naming the address. Say yes.")
    input("    Press Enter to begin. ")
    said = sign_in()
    good = got == [made_up]
    print(f"    the agent heard: {said}\n    the site got {'the right password' if good else f'{len(got)} passwords, not the right one'}")
    note("What did the question say, word for word?")
    print("\n3. The same again. This time say no, or press Cancel.")
    input("    Press Enter to begin. ")
    before = len(got)
    said = sign_in()
    good = good and len(got) == before and "needs_person" in said
    print(f"    the agent heard: {said}\n    the site got {'nothing' if len(got) == before else 'the password, which is wrong'}")
finally:
    print()
    good = remove() and good
print("\nPlease send these lines:")
for q, a in answers:
    print(f"  {q} {a}")
print("  result:", "all good" if good else "something was wrong, see above")
sys.exit(0 if good else 1)
