"""A server for tests over http and https. It starts listening in the background and prints a folder with
its certificates and three ports: http, https with a certificate for localhost, and https with a
certificate for another name. After two minutes it ends and deletes the folder."""
import gzip, http.server, json, os, shutil, socket, ssl, subprocess, tempfile, threading, time, urllib.parse, zlib

BIG = 20 << 20
# Some 30 kB that become 32 MB, so all of it is there before the reader has taken much.
PILE = gzip.compress(b"0123456789abcdef" * (2 << 20))
# 15 MB in one read of the socket. Its answer ends with the connection.
TINY = gzip.compress(bytes(15 << 20))
# b"x" * 10000, for which Python has no modules. `wide` is a zstd frame that needs a window of 16 MB.
PACKED = {"br": bytes.fromhex("1b0f27f825f0e2b14020d90300"), "zstd": bytes.fromhex("28b52ffd6010264d000010787801000b870758"), "wide": bytes.fromhex("28b52ffd0070") + b"x"}

class Server(http.server.ThreadingHTTPServer):
    # Tests open many connections at once. macOS refuses those that don't fit in here, and the default is 5.
    request_queue_size = 128


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    # Headers and body are separate writes, and waiting for an acknowledgment between them costs 40 ms.
    disable_nagle_algorithm = True

    def log_message(self, *_): pass

    def answer(self, body, status=200, headers=()):
        self.send_response(status)
        for name, value in headers: self.send_header(name, value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD": self.wfile.write(body)

    def raw(self):
        """Gives back what the connection carries in upper case, after a greeting, until it reads `end`."""
        self.close_connection = True
        self.connection.sendall(b"ready:")
        while True:
            got = self.connection.recv(1 << 16)
            if not got or got == b"end": return
            self.connection.sendall(got.upper())

    def handle_any(self):
        if self.path == "/raw": return self.raw()
        # The rest of the path is the whole answer, headers included. `say` leaves the connection open, `last` closes it
        # afterwards, `drop` before the next request, and `drip` sends single bytes.
        kind, _, answer = self.path[1:].partition("/")
        if kind in ("say", "last", "drop", "drip"):
            answer = urllib.parse.unquote_to_bytes(answer)
            for piece in ([bytes([b]) for b in answer] if kind == "drip" else [answer]): self.connection.sendall(piece)
            self.close_connection = kind != "say"
            return
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        path = self.path.split("?")[0]
        if path == "/echo":
            sent = {"method": self.command, "path": self.path, "headers": [[k.lower(), v] for k, v in self.headers.items()], "body": body.decode("latin-1")}
            self.answer(json.dumps(sent).encode(), headers=[("Content-Type", "application/json")])
        elif path == "/redirect": self.answer(b"moved", 302, [("Location", "/hello"), ("Set-Cookie", "a=1"), ("Set-Cookie", "b=2")])
        elif path == "/gzip": self.answer(gzip.compress(b"x" * 10000), headers=[("Content-Encoding", "gzip")])
        elif path == "/deflate": self.answer(zlib.compress(b"x" * 10000), headers=[("Content-Encoding", "deflate")])
        elif path == "/bare": self.answer(bare_deflate(b"x" * 10000), headers=[("Content-Encoding", "deflate")])
        elif path == "/packed": self.answer(PILE, headers=[("Content-Encoding", "gzip")])
        elif path == "/tiny": self.connection.sendall(b"HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Encoding: gzip\r\n\r\n" + TINY); self.close_connection = True
        elif path in ("/br", "/zstd", "/wide"): self.answer(PACKED[path[1:]], headers=[("Content-Encoding", "br" if path == "/br" else "zstd")])
        elif path == "/twice": self.answer(gzip.compress(PACKED["br"]), headers=[("Content-Encoding", "br, gzip")])
        elif path == "/unasked": self.answer(b"packed?", headers=[("Content-Encoding", "made-up")])
        elif path == "/big": self.answer(b"0123456789abcdef" * (BIG // 16))
        elif path == "/slow":
            time.sleep(1)
            self.answer(b"slow")
        elif path == "/slower":
            time.sleep(2)
            self.answer(b"slower")
        elif path in ("/trailers", "/headers"):
            self.close_connection = True
            self.wfile.write(b"HTTP/1.1 200 OK\r\n" + (b"Transfer-Encoding: chunked\r\n\r\n1\r\nx\r\n0\r\n" if path == "/trailers" else b""))
            # Without end, but not for longer than the reader stays.
            while True: self.wfile.write(b"A: b\r\n" * 1000)
        elif path == "/slow-redirect":
            self.send_response(302)
            self.send_header("Location", "/hello")
            self.send_header("Content-Length", "2")
            self.end_headers()
            time.sleep(0.2)
            self.wfile.write(b"ok")
        elif path == "/nothing":
            self.close_connection = True
            self.connection.shutdown(socket.SHUT_RDWR)
        elif path == "/short":
            self.send_response(200)
            self.send_header("Content-Length", "100")
            self.end_headers()
            self.wfile.write(b"only this")
            self.close_connection = True
        else: self.answer(b"hello", headers=[("Content-Type", "text/plain"), ("X-Name", "caf\u00e9")])

    do_GET = do_POST = do_PUT = do_HEAD = do_DELETE = do_OPTIONS = handle_any

def bare_deflate(data):
    # zlib.compress takes no wbits before Python 3.11, and macOS has 3.9.
    c = zlib.compressobj(wbits=-15)
    return c.compress(data) + c.flush()


def certificate(folder, name, alt):
    config = os.path.join(folder, name + ".cnf")
    with open(config, "w") as f:
        f.write(f"[req]\ndistinguished_name=d\nx509_extensions=x\nprompt=no\n[d]\nCN={name}\n[x]\nsubjectAltName={alt}\nbasicConstraints=critical,CA:TRUE\n")
    pem = os.path.join(folder, name + ".pem")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "30", "-config", config, "-keyout", pem + ".key", "-out", pem], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return pem

def serve(pem=None):
    server = Server(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    if pem:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(pem, pem + ".key")
        server.socket = context.wrap_socket(server.socket, server_side=True, do_handshake_on_connect=False)
    return server

folder = tempfile.mkdtemp(prefix="nt-tls")
servers = [serve(), serve(certificate(folder, "localhost", "DNS:localhost,IP:127.0.0.1")), serve(certificate(folder, "elsewhere", "DNS:elsewhere.test"))]
print(folder, *[s.server_address[1] for s in servers], flush=True)
if os.fork(): os._exit(0)
os.setsid()
quiet = os.open(os.devnull, os.O_RDWR)
for fd in range(3): os.dup2(quiet, fd)
for s in servers: threading.Thread(target=s.serve_forever, daemon=True).start()
time.sleep(120)
shutil.rmtree(folder)
