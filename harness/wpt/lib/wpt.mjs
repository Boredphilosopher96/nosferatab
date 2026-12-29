// The checkout of web-platform-tests at the pinned commit, its list of tests, and its server.
import fs from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { spawn, execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { CACHE } from '../../runner/lib/paths.mjs';

export const HERE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const PIN = JSON.parse(fs.readFileSync(path.join(HERE, 'pin.json'), 'utf8'));
export const ROOT = process.env.WPT_ROOT || path.join(CACHE, `wpt-${PIN.commit}`);
const HOST = 'web-platform.test';

// Downloads and unpacks the checkout, once. It is 110 MB to load and 1 GB on disk.
export function fetchTests() {
  if (fs.existsSync(path.join(ROOT, 'wpt'))) return;
  fs.mkdirSync(CACHE, { recursive: true });
  const work = fs.mkdtempSync(path.join(CACHE, 'wpt-download-'));
  try {
    const file = path.join(work, 'wpt.tgz'), out = path.join(work, 'wpt');
    // GitHub sometimes refuses it for a minute or two (429), and a failure here costs CI the whole job.
    execFileSync('curl', ['-fsSL', '--retry', '8', '--retry-delay', '30', '-o', file, `https://codeload.github.com/${PIN.repository}/tar.gz/${PIN.commit}`],
      { stdio: ['ignore', 'ignore', 'inherit'] });
    fs.mkdirSync(out);
    execFileSync('tar', ['xzf', file, '-C', out, '--strip-components=1']);
    fs.renameSync(out, ROOT);
  } finally {
    fs.rmSync(work, { recursive: true, force: true });
  }
}

export function checkHosts() {
  if (!/\sweb-platform\.test\b/.test(fs.readFileSync('/etc/hosts', 'utf8'))) {
    throw new Error(`the tests' host names are not in /etc/hosts. Add them once with:\n  (cd ${ROOT} && ./wpt make-hosts-file) | sudo tee -a /etc/hosts`);
  }
}

// All tests below the given directories, as { url, type, long, refs, fuzzy }. With `https` also those that
// want a secure page: they get one from http://localhost, which browsers trust as much. With `tls` these come
// over HTTPS from the tests' own host, and those inside of service workers run too.
export function listTests(dirs, https, tls) {
  const file = path.join(ROOT, 'MANIFEST.json');
  if (!fs.existsSync(file)) {
    execFileSync('./wpt', ['manifest', '--no-download', '-p', file], { cwd: ROOT, stdio: ['ignore', 'ignore', 'inherit'] });
  }
  const { items } = JSON.parse(fs.readFileSync(file, 'utf8'));
  const tests = [];
  const visit = (type, tree, at) => {
    for (const [name, node] of Object.entries(tree)) {
      const here = at ? `${at}/${name}` : name;
      if (!Array.isArray(node)) {
        if (dirs.some((d) => d === here || d.startsWith(`${here}/`) || here.startsWith(`${d}/`))) visit(type, node, here);
        continue;
      }
      if (!dirs.some((d) => here === d || here.startsWith(`${d}/`))) continue;
      for (const [url, ...rest] of node.slice(1)) {
        const extra = rest.at(-1) ?? {};
        const test = { url: `/${url ?? here}`, type, long: extra.timeout === 'long' };
        if (type === 'reftest') {
          test.refs = rest[0];
          test.fuzzy = readFuzzy(extra.fuzzy);
        }
        tests.push(test);
      }
    }
  };
  for (const type of ['testharness', 'reftest', 'crashtest']) visit(type, items[type] ?? {}, '');
  return tests.filter((t) => !(tls ? /\.h2\b/ : /\.(h2|serviceworker)\b/).test(t.url) && (https || tls || !isSecure(t.url))).sort((a, b) => (a.url < b.url ? -1 : 1));
}

const isSecure = (url) => /\.https\b/.test(url);
export const originFor = (url, { origin, secure }) => (isSecure(url) ? secure ?? origin.replace(HOST, 'localhost') : origin);

// [[[url, ref, relation] or null, [[least, most] channel, [least, most] pixels]], ...]
const readFuzzy = (list) => (list ?? []).map(([key, limits]) => ({ ref: key?.[1] ?? null, limits }));
export const fuzzyFor = (test, ref) => (test.fuzzy.find((f) => f.ref === ref) ?? test.fuzzy.find((f) => !f.ref))?.limits ?? [[0, 0], [0, 0]];

const freePort = () => new Promise((resolve) => {
  const s = net.createServer().listen(0, () => { const { port } = s.address(); s.close(() => resolve(port)); });
});

export class Server {
  // On ports of its own, so that several runs can go on at once.
  static async start(tls) {
    checkHosts();
    for (const name of ['testharnessreport.js', 'testdriver-vendor.js']) {
      const wanted = fs.readFileSync(path.join(HERE, 'inject', name)), at = path.join(ROOT, 'resources', name);
      if (wanted.equals(fs.readFileSync(at))) continue;
      fs.writeFileSync(`${at}.${process.pid}`, wanted);
      fs.renameSync(`${at}.${process.pid}`, at);
    }
    const self = new Server();
    const port = await freePort(), safe = tls ? await freePort() : 'auto';
    self.origin = `http://${HOST}:${port}`;
    if (tls) self.secure = `https://${HOST}:${safe}`;
    self.config = path.join(os.tmpdir(), `wpt-config-${process.pid}.json`);
    fs.writeFileSync(self.config, JSON.stringify({ check_subdomains: false, ports: { http: [port, 'auto'], https: [safe, 'auto'], ws: ['auto'], wss: ['auto'] } }));
    self.child = spawn('./wpt', ['serve', '--no-h2', '--config', self.config], { cwd: ROOT, detached: true, stdio: ['ignore', 'pipe', 'pipe'] });
    let log = '';
    for (const s of [self.child.stdout, self.child.stderr]) s.on('data', (d) => { log = (log + d).slice(-4000); });
    self.child.on('exit', () => { self.gone = true; });
    const answer = () => new Promise((resolve) => {
      http.get(`${self.origin}/websockets/constants.sub.js`, (r) => {
        let text = '';
        r.on('data', (d) => { text += d; }).on('end', () => resolve(r.statusCode === 200 ? text : '')).on('error', () => resolve(''));
      }).on('error', () => resolve(''));
    });
    const listens = (at) => new Promise((resolve) => {
      const s = net.connect(at, HOST, () => { s.destroy(); resolve(true); }).on('error', () => resolve(false));
    });
    // The one for sockets is a server of its own, and starts later.
    const answers = async () => {
      const sockets = /'ws';\s*__PORT = "(\d+)"/.exec(await answer());
      return sockets !== null && listens(Number(sockets[1]));
    };
    for (let i = 0; !(await answers()); i++) {
      if (self.gone || i > 600) { self.stop(); throw new Error(`the tests' server did not start\n${log}`); }
      await new Promise((r) => setTimeout(r, 100));
    }
    return self;
  }

  stop() {
    fs.rmSync(this.config, { force: true });
    try { process.kill(-this.child.pid, 'SIGINT'); } catch { /* it has ended */ }
    const child = this.child;
    setTimeout(() => { try { process.kill(-child.pid, 'SIGKILL'); } catch { /* it has ended */ } }, 1500);
  }
}
