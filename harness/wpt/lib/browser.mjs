// A browser, driven over its debugging pipe. The same code drives Chromium and Nosferatab.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { chromiumFlags, fetchChromium } from '../../runner/lib/chromium.mjs';
import { pinFontRendering } from '../../runner/lib/fonts.mjs';

// As WPT's own runner does: a camera and microphones made up for tests.
const FAKES = ['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream'];

export class Browser {
  static async chromium() {
    pinFontRendering();
    const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'wpt-profile-'));
    const flags = chromiumFlags(profile).filter((f) => !f.startsWith('--host-resolver-rules'));
    return new Browser(await fetchChromium(), [...flags, '--disable-popup-blocking', '--ignore-certificate-errors', ...FAKES, '--remote-debugging-pipe', 'about:blank'], { profile });
  }

  // `memory` is the most that the process may hold, in MB.
  static nosferatab(exe, memory) {
    pinFontRendering();
    return new Browser(exe, ['--remote-debugging-pipe', ...FAKES], { memory });
  }

  constructor(exe, args, { profile, memory }) {
    const env = { ...process.env };
    for (const k of Object.keys(env)) if (/_proxy$/i.test(k)) delete env[k];
    this.profile = profile;
    this.child = spawn(exe, args, { env, detached: true, stdio: ['ignore', 'ignore', 'pipe', 'pipe', 'pipe'] });
    this.pending = new Map();
    this.sessions = new Map();
    this.nextId = 0;
    this.log = '';
    this.child.stderr.on('data', (d) => { this.log = (this.log + d).slice(-3000); });
    this.exited = new Promise((resolve) => {
      const end = (why) => {
        this.dead ??= why;
        for (const p of this.pending.values()) p.reject(new Error(this.dead));
        this.pending.clear();
        clearInterval(this.watch);
        resolve();
      };
      this.child.on('error', (e) => end(`did not start: ${e.message}`));
      this.child.on('exit', (code, signal) => end(`exited with ${code ?? signal}`));
    });
    this.child.stdio[3].on('error', () => {});
    if (memory && process.platform === 'linux') {
      this.watch = setInterval(() => {
        let pages;
        try { pages = Number(fs.readFileSync(`/proc/${this.child.pid}/statm`, 'utf8').split(' ')[1]); } catch { return; }
        if (pages * 4096 > memory * 2 ** 20) { this.dead = `used more than ${memory} MB`; this.child.kill('SIGKILL'); }
      }, 100);
    }
    let chunks = [];
    this.child.stdio[4].on('data', (d) => {
      let end;
      while ((end = d.indexOf(0)) >= 0) {
        chunks.push(d.subarray(0, end));
        this.receive(JSON.parse(Buffer.concat(chunks).toString('utf8')));
        chunks = [];
        d = d.subarray(end + 1);
      }
      if (d.length) chunks.push(d);
    });
  }

  receive(msg) {
    if (msg.id) {
      const p = this.pending.get(msg.id);
      this.pending.delete(msg.id);
      if (msg.error) p?.reject(new Error(`${p.method}: ${msg.error.message}`));
      else p?.resolve(msg.result);
    } else this.sessions.get(msg.sessionId)?.(msg);
  }

  send(method, params = {}, sessionId) {
    if (this.dead) return Promise.reject(new Error(this.dead));
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject, method });
      this.child.stdio[3].write(`${JSON.stringify({ id, method, params, sessionId })}\0`);
    });
  }

  // Opens an empty page of its own context, 800x600 as the tests expect.
  async page() {
    const { browserContextId } = await this.send('Target.createBrowserContext');
    const { targetId } = await this.send('Target.createTarget', { url: 'about:blank', browserContextId });
    const { sessionId } = await this.send('Target.attachToTarget', { targetId, flatten: true });
    const page = new Page(this, sessionId, browserContextId);
    await Promise.all([page.call('Page.enable'), page.call('Runtime.enable'),
      // The other hosts of the tests have a certificate that nobody signed.
      page.call('Security.setIgnoreCertificateErrors', { ignore: true }),
      page.call('Emulation.setDeviceMetricsOverride', { width: 800, height: 600, deviceScaleFactor: 1, mobile: false }),
      page.call('Emulation.setFocusEmulationEnabled', { enabled: true })]);
    return page;
  }

  kill() {
    // Chromium's children are in the same process group.
    try { process.kill(-this.child.pid, 'SIGKILL'); } catch { /* it has ended */ }
    return this.exited.then(() => { if (this.profile) fs.rmSync(this.profile, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 }); });
  }
}

export class Page {
  constructor(browser, sessionId, contextId) {
    Object.assign(this, { browser, sessionId, contextId, handlers: {} });
    browser.sessions.set(sessionId, (msg) => this.handlers[msg.method]?.(msg.params));
  }

  call(method, params) { return this.browser.send(method, params, this.sessionId); }

  async navigate(url) {
    const loaded = new Promise((r) => { this.handlers['Page.loadEventFired'] = r; });
    const nav = await this.call('Page.navigate', { url });
    if (nav.errorText) throw new Error(`cannot open the page: ${nav.errorText}`);
    return loaded;
  }

  async evaluate(expression, contextId) {
    const r = await this.call('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, contextId });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text);
    return r.result.value;
  }

  close() {
    this.browser.sessions.delete(this.sessionId);
    return this.browser.send('Target.disposeBrowserContext', { browserContextId: this.contextId }).catch(() => {});
  }
}
