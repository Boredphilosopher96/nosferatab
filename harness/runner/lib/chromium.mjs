// The pinned Chromium: download, launch over a debugging pipe, and capture one case.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import crypto from 'node:crypto';
import { spawn, execFileSync } from 'node:child_process';
import { pathToFileURL } from 'node:url';
import { CACHE, FIXTURES, HARNESS, PLATFORM, SNAPSHOT_SCRIPT } from './paths.mjs';

export const PIN = JSON.parse(fs.readFileSync(path.join(HARNESS, 'chromium.json'), 'utf8'));

// The two builds of the pin: `chrome` is what people use and makes the references. The smaller and
// faster `chrome-headless-shell` is the harder opponent, so it is the baseline of the benchmarks.
function locate(product) {
  const build = PIN.builds[product][PLATFORM];
  if (!build) throw new Error(`no pinned Chromium for ${PLATFORM}`);
  const dir = path.join(CACHE, `${product}-${PIN.version}`);
  return { ...build, dir, exe: path.join(dir, `${product}-${build.archive}`, build.executable) };
}

// Returns the path of a pinned build, downloading it first if needed.
export async function fetchChromium(product = 'chrome') {
  if (product === 'chrome' && process.env.HARNESS_CHROMIUM) return process.env.HARNESS_CHROMIUM;
  const { archive, sha256, dir, exe } = locate(product);
  if (fs.existsSync(exe)) return exe;
  const url = `${PIN.source}/${PIN.version}/${archive}/${product}-${archive}.zip`;
  fs.mkdirSync(CACHE, { recursive: true });
  const work = fs.mkdtempSync(path.join(CACHE, 'download-'));
  try {
    const zip = path.join(work, 'chromium.zip');
    execFileSync('curl', ['-fsSL', '--retry', '3', '-o', zip, url], { stdio: ['ignore', 'ignore', 'inherit'] });
    const actual = crypto.createHash('sha256').update(fs.readFileSync(zip)).digest('hex');
    if (actual !== sha256) throw new Error(`checksum mismatch for ${url}\n  expected ${sha256}\n  actual   ${actual}`);
    const unpacked = path.join(work, 'unpacked');
    execFileSync('unzip', ['-q', zip, '-d', unpacked]);
    fs.renameSync(unpacked, dir);
  } finally {
    fs.rmSync(work, { recursive: true, force: true });
  }
  return exe;
}

// Flags that remove machine-dependent rendering: software raster, sRGB, grayscale text, no scrollbars.
export function chromiumFlags(profileDir, onLinux = process.platform === 'linux') {
  const flags = [
    '--headless', '--disable-gpu', '--force-color-profile=srgb', '--disable-lcd-text', '--hide-scrollbars',
    '--no-first-run', '--no-default-browser-check', '--disable-extensions', '--disable-sync',
    '--disable-background-networking', '--disable-component-update', '--disable-breakpad', '--mute-audio',
    '--disable-default-apps', '--disable-search-engine-choice-screen', '--metrics-recording-only',
    '--no-proxy-server', '--host-resolver-rules=MAP * ~NOTFOUND', // nothing the harness loads needs a network
    // After a small change Chromium draws only that part of a tile again, so what a curve or a letter looks
    // like at the edge of the part depends on how the page got there. With this, a page looks as if drawn fresh.
    '--disable-partial-raster',
    '--password-store=basic', '--use-mock-keychain', `--user-data-dir=${profileDir}`,
  ];
  // Hinting exists only on Linux, and hosted Linux runners and containers block Chromium's sandbox.
  // Only the harness's own local fixtures are ever loaded.
  if (onLinux) flags.push('--font-render-hinting=none', '--no-sandbox');
  return flags;
}

const MEDIA = [
  { name: 'prefers-color-scheme', value: 'light' }, { name: 'prefers-reduced-motion', value: 'no-preference' },
  { name: 'forced-colors', value: 'none' }, { name: 'prefers-contrast', value: 'no-preference' },
];

// A page's scale is emulated, as Playwright does it, so layout works in CSS px. Font metrics also depend
// on the scale, and it can reach a new process after the first layout. So each capture first opens this
// page, and the fixture then loads in a process that already has the scale.
const WARM_UP = pathToFileURL(path.join(FIXTURES, '00-bench', 'blank.html')).href;

const SETTLE = `(async () => {
  const frame = () => new Promise((r) => requestAnimationFrame(r));
  while (document.documentElement.classList.contains('reftest-wait')) await frame();
  await document.fonts.ready;
  await Promise.all([...document.images].map((i) => i.decode().catch(() => {})));
  await frame(); await frame();
})()`;

export class Chromium {
  // `more` flags are for looks at Chromium that no reference depends on.
  static async launch(more = []) {
    const self = new Chromium();
    self.profile = fs.mkdtempSync(path.join(os.tmpdir(), 'harness-profile-'));
    self.child = spawn(await fetchChromium(), [...chromiumFlags(self.profile), ...more, '--remote-debugging-pipe'],
      { stdio: ['ignore', 'ignore', 'pipe', 'pipe', 'pipe'] });
    self.pending = new Map();
    self.listeners = new Set();
    self.nextId = 0;
    self.log = '';
    self.child.stderr.on('data', (d) => { self.log = (self.log + d).slice(-4000); });
    const fail = (why) => {
      self.dead = new Error(`Chromium ${why}\n${self.log}`);
      for (const p of self.pending.values()) p.reject(self.dead);
      self.pending.clear();
    };
    self.child.on('error', (e) => fail(`failed to start: ${e.message}`));
    self.exited = new Promise((r) => self.child.on('exit', (code, sig) => { fail(`exited (${code ?? sig})`); r(); }));
    self.child.stdio[3].on('error', () => {});
    let chunks = [];
    self.child.stdio[4].on('data', (d) => {
      let end;
      while ((end = d.indexOf(0)) >= 0) {
        chunks.push(d.subarray(0, end));
        self.receive(JSON.parse(Buffer.concat(chunks).toString('utf8')));
        chunks = [];
        d = d.subarray(end + 1);
      }
      if (d.length) chunks.push(d);
    });
    return self;
  }

  receive(msg) {
    if (msg.id) {
      const p = this.pending.get(msg.id);
      this.pending.delete(msg.id);
      if (msg.error) p?.reject(new Error(`${p.method}: ${msg.error.message}`));
      else p?.resolve(msg.result);
    } else for (const l of this.listeners) l(msg);
  }

  send(method, params = {}, sessionId) {
    if (this.dead) return Promise.reject(this.dead);
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject, method });
      this.child.stdio[3].write(JSON.stringify({ id, method, params, sessionId }) + '\0');
    });
  }

  // Returns { png, snapshot, problems }. Problems are page errors and failed loads, which mean a broken fixture.
  async capture({ url, width, height, dpr }, { css, timeout = 20000 } = {}) {
    const { browserContextId } = await this.send('Target.createBrowserContext');
    const { targetId } = await this.send('Target.createTarget', { url: 'about:blank', browserContextId });
    const { sessionId } = await this.send('Target.attachToTarget', { targetId, flatten: true });
    const call = (m, p) => this.send(m, p, sessionId);
    const problems = [];
    let loaded;
    const listener = (msg) => {
      if (msg.sessionId !== sessionId) return;
      if (msg.method === 'Page.loadEventFired') loaded();
      if (msg.method === 'Runtime.exceptionThrown') {
        const d = msg.params.exceptionDetails;
        problems.push(d.exception?.description ?? d.text);
      }
      if (msg.method === 'Network.loadingFailed') problems.push(`load failed: ${msg.params.errorText}`);
    };
    this.listeners.add(listener);
    const work = async () => {
      await Promise.all([call('Page.enable'), call('Runtime.enable'), call('Network.enable'),
        call('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: dpr, mobile: false })]);
      // What Playwright sets by default, so that the machine's own appearance settings don't matter.
      await call('Emulation.setEmulatedMedia', { features: MEDIA });
      const open = async (page) => {
        const load = new Promise((r) => { loaded = r; });
        const nav = await call('Page.navigate', { url: page });
        if (nav.errorText) throw new Error(`cannot open ${page}: ${nav.errorText}`);
        await load;
      };
      await open(WARM_UP);
      await open(url);
      const run = async (expression) => {
        const r = await call('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
        if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text);
        return r.result.value;
      };
      if (css) {
        await run(`document.documentElement.appendChild(document.createElement('style')).textContent = ${JSON.stringify(css)}; 0`);
      }
      await run(SETTLE);
      const shot = await call('Page.captureScreenshot', { format: 'png' });
      return {
        png: Buffer.from(shot.data, 'base64'),
        snapshot: await run(fs.readFileSync(SNAPSHOT_SCRIPT, 'utf8')),
        problems,
      };
    };
    let timer;
    try {
      return await Promise.race([work(), new Promise((_, reject) => {
        timer = setTimeout(() => reject(new Error(`timed out after ${timeout} ms on ${url}`)), timeout);
      })]);
    } finally {
      clearTimeout(timer);
      this.listeners.delete(listener);
      await this.send('Target.disposeBrowserContext', { browserContextId }).catch(() => {});
    }
  }

  async close() {
    this.send('Browser.close').catch(() => {});
    const timer = setTimeout(() => this.child.kill('SIGKILL'), 5000);
    await this.exited;
    clearTimeout(timer);
    fs.rmSync(this.profile, { recursive: true, force: true, maxRetries: 5 });
  }
}
