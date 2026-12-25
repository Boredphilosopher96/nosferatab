// The browsers under test: how to get, start and talk to each one.
import crypto from 'node:crypto';
import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { chromiumFlags, fetchChromium, PIN } from '../runner/lib/chromium.mjs';
import { CACHE, PLATFORM } from '../runner/lib/paths.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const VERSIONS = JSON.parse(fs.readFileSync(path.join(HERE, 'versions.json'), 'utf8'));
const run = (cmd, args) => execFileSync(cmd, args, { stdio: ['ignore', 'pipe', 'inherit'] }).toString();

export function tool(name) {
  const source = path.join(HERE, `${name}.c`), exe = path.join(CACHE, name);
  if (!fs.existsSync(exe) || fs.statSync(exe).mtimeMs < fs.statSync(source).mtimeMs) {
    fs.mkdirSync(CACHE, { recursive: true });
    run('cc', ['-O2', '-Wall', '-o', exe, source]);
  }
  return exe;
}

function fetchLightpanda() {
  const { version, source, builds } = VERSIONS.lightpanda;
  const { file, sha256 } = builds[PLATFORM] ?? {};
  if (!file) throw new Error(`no pinned Lightpanda for ${PLATFORM}`);
  const exe = path.join(CACHE, `lightpanda-${version}`);
  if (fs.existsSync(exe)) return exe;
  fs.mkdirSync(CACHE, { recursive: true });
  const part = `${exe}.part`;
  run('curl', ['-fsSL', '--retry', '3', '-o', part, `${source}/${file}`]);
  const actual = crypto.createHash('sha256').update(fs.readFileSync(part)).digest('hex');
  if (actual !== sha256) throw new Error(`checksum mismatch for ${file}: ${actual}`);
  fs.chmodSync(part, 0o755);
  fs.renameSync(part, exe);
  return exe;
}

// Lightpanda's own benchmark pages, at a pinned commit.
export function fetchDemo() {
  const { source, commit } = VERSIONS.lightpandaDemo;
  const dir = path.join(CACHE, `lightpanda-demo-${commit}`);
  if (!fs.existsSync(dir)) {
    const part = `${dir}.part`;
    fs.rmSync(part, { recursive: true, force: true });
    fs.mkdirSync(part, { recursive: true });
    const git = (...args) => run('git', ['-C', part, ...args]);
    git('init', '-q');
    git('fetch', '-q', '--depth', '1', source, commit);
    git('-c', 'advice.detachedHead=false', 'checkout', '-q', 'FETCH_HEAD');
    fs.renameSync(part, dir);
  }
  return path.join(dir, 'public');
}

export const freePort = () => new Promise((resolve, reject) => {
  const s = net.createServer().on('error', reject);
  s.listen(0, '127.0.0.1', () => { const { port } = s.address(); s.close(() => resolve(port)); });
});

// `serve` gives the arguments that start a CDP server. `dump` loads one page, prints its DOM and
// exits. `shot` does the same with a picture, and is missing where the picture isn't a real one.
export async function subjects(names, own) {
  const all = {
    async chrome() {
      const exe = await fetchChromium('chrome-headless-shell');
      const base = (dir) => chromiumFlags(path.join(dir, 'profile')).map((f) =>
        (f.startsWith('--host-resolver-rules') ? '--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE 127.0.0.1' : f));
      return {
        name: `chrome-headless-shell ${PIN.version}`,
        serve: (port, dir) => [exe, ...base(dir), `--remote-debugging-port=${port}`],
        dump: (url, dir) => [exe, ...base(dir), '--dump-dom', url],
        shot: (url, dir) => [exe, ...base(dir), '--window-size=1280,720', `--screenshot=${path.join(dir, 'shot.png')}`, url],
        pixels: true,
      };
    },
    async lightpanda() {
      const exe = fetchLightpanda();
      return {
        name: `lightpanda ${VERSIONS.lightpanda.version}`,
        serve: (port) => [exe, 'serve', '--host', '127.0.0.1', '--port', String(port), '--cdp-max-connections', '200'],
        dump: (url) => [exe, 'fetch', '--dump', 'html', url],
        // Its PNG is text at layout positions, without backgrounds, borders, images or page fonts.
        pixels: false,
      };
    },
    // The floor: a server that answers without doing anything. See null-browser.mjs.
    async none() {
      return {
        name: 'no browser',
        serve: (port) => [process.execPath, path.join(HERE, 'null-browser.mjs'), '--port', String(port)],
        only: ['steps', 'campfire'],
        pixels: false,
      };
    },
    async nosferatab() {
      if (!own) throw new Error('nosferatab needs --browser PATH');
      return {
        name: 'nosferatab',
        serve: (port) => [own, 'serve', '--port', String(port)],
        dump: (url) => [own, 'dump', url],
        shot: (url, dir) => [own, 'capture', url, '--viewport', '1280x720', '--out', dir],
        shotFile: 'screenshot.png',
        pixels: true,
      };
    },
  };
  const out = [];
  for (const n of names) {
    if (!all[n]) throw new Error(`unknown browser ${n}: use ${Object.keys(all).join(', ')}`);
    out.push({ id: n, ...(await all[n]()) });
  }
  return out;
}

export const env = { ...process.env, LIGHTPANDA_DISABLE_TELEMETRY: 'true' };

export class Server {
  static async start(subject) {
    const self = new Server();
    self.dir = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-perf-'));
    self.port = await freePort();
    const [cmd, ...args] = subject.serve(self.port, self.dir);
    self.child = spawn(cmd, args, { stdio: 'ignore', env, detached: true });
    self.exited = new Promise((r) => self.child.on('exit', r));
    let failed;
    self.child.on('error', (e) => { failed = e; });
    const t0 = performance.now();
    for (;;) {
      if (failed) throw failed;
      if (self.child.exitCode !== null) throw new Error(`${subject.name} stopped with ${self.child.exitCode}`);
      if (performance.now() - t0 > 15000) { self.stop(); throw new Error(`${subject.name} did not start`); }
      try {
        const r = await fetch(`http://127.0.0.1:${self.port}/json/version`);
        self.ws = (await r.json()).webSocketDebuggerUrl;
        break;
      } catch { await new Promise((r) => setTimeout(r, 5)); }
    }
    return self;
  }

  async memory() { return JSON.parse(run(tool('treemem'), [String(this.child.pid)])); }

  // Samples until the returned function is called, which gives the peak.
  watch(ms = 20) {
    const p = spawn(tool('treemem'), ['-w', String(ms), String(this.child.pid)], { stdio: ['pipe', 'pipe', 'inherit'] });
    let out = '';
    p.stdout.on('data', (d) => { out += d; });
    const done = new Promise((r) => p.on('close', r));
    return async () => { p.stdin.end(); await done; return JSON.parse(out); };
  }

  async stop() {
    try { process.kill(-this.child.pid, 'SIGKILL'); } catch { /* already gone */ }
    await this.exited;
    fs.rmSync(this.dir, { recursive: true, force: true, maxRetries: 5 });
  }
}

// One CDP connection with at most one open page, in a browser context of its own.
export class Page {
  static async open(server) {
    const self = new Page();
    self.pending = new Map();
    self.waiters = new Map();
    self.nextId = 0;
    self.ws = new WebSocket(server.ws);
    await new Promise((resolve, reject) => { self.ws.onopen = resolve; self.ws.onerror = () => reject(new Error('cannot connect')); });
    self.ws.onclose = () => { for (const p of self.pending.values()) p.reject(new Error('the browser closed the connection')); };
    self.ws.onmessage = ({ data }) => {
      const m = JSON.parse(data);
      if (m.id) {
        const p = self.pending.get(m.id);
        self.pending.delete(m.id);
        if (m.error) p?.reject(new Error(`${p.method}: ${m.error.message}`)); else p?.resolve(m.result);
      } else { const w = self.waiters.get(m.method); self.waiters.delete(m.method); w?.(m.params); }
    };
    return self;
  }

  send(method, params = {}, session = this.session) {
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject, method });
      this.ws.send(JSON.stringify({ id, method, params, sessionId: session ?? undefined }));
    });
  }

  event(method) { return new Promise((r) => this.waiters.set(method, r)); }

  async create() {
    this.context = (await this.send('Target.createBrowserContext', {}, null)).browserContextId;
    this.target = (await this.send('Target.createTarget', { url: 'about:blank', browserContextId: this.context }, null)).targetId;
    this.session = (await this.send('Target.attachToTarget', { targetId: this.target, flatten: true }, null)).sessionId;
    await this.send('Page.enable');
  }

  async goto(url) {
    const load = this.event('Page.loadEventFired');
    const r = await this.send('Page.navigate', { url });
    if (r.errorText) throw new Error(`${url}: ${r.errorText}`);
    await load;
  }

  async eval(expression, awaitPromise = false) {
    const r = await this.send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text);
    return r.result.value;
  }

  async until(expression, timeout = 5000) {
    const t0 = performance.now();
    while (!(await this.eval(expression))) if (performance.now() - t0 > timeout) throw new Error(`never true: ${expression}`);
  }

  async destroy() {
    await this.send('Target.closeTarget', { targetId: this.target }, null);
    await this.send('Target.disposeBrowserContext', { browserContextId: this.context }, null);
    this.session = undefined;
  }

  close() { this.ws.onclose = null; this.ws.close(); }
}
