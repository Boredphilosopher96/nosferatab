// What being watched costs: how long a screencast frame takes to arrive, and the memory of a recording.
// See "Video" in README.md.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { parseArgs } from 'node:util';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { chromiumFlags, fetchChromium, PIN } from '../runner/lib/chromium.mjs';
import { tool } from './browsers.mjs';

const { values: o } = parseArgs({ options: {
  browser: { type: 'string' }, only: { type: 'string', default: 'latency,start,memory' }, changes: { type: 'string', default: '120' },
  runs: { type: 'string', default: '3' }, 'no-chrome': { type: 'boolean', default: false },
} });
if (!o.browser) throw new Error('give the program with --browser PATH');
const CARD = path.join(path.dirname(fileURLToPath(import.meta.url)), '../fixtures/00-bench/card.html');
const own = path.resolve(o.browser), wanted = o.only.split(','), changes = Number(o.changes);
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-video-'));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const at = (sorted, share) => sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * share))];

// Messages that end with `end` on two streams of a program.
class Peer {
  constructor(cmd, args, stdio, [input, output], end) {
    this.child = spawn(cmd, args, { stdio, cwd: dir, env: { ...process.env, PWD: dir } });
    this.exited = new Promise((r) => { this.child.on('exit', r); });
    this.input = this.child.stdio[input];
    this.input.on('error', () => {});
    this.end = end;
    this.pending = new Map();
    this.waiters = new Map();
    this.nextId = 0;
    const fail = (why) => { for (const p of this.pending.values()) p.reject(why); };
    this.child.on('error', fail);
    this.child.on('exit', (code) => fail(new Error(`${cmd} stopped with ${code}`)));
    let parts = [];
    this.child.stdio[output].on('data', (d) => {
      for (let i; (i = d.indexOf(end)) >= 0; d = d.subarray(i + 1)) {
        this.take(JSON.parse(Buffer.concat([...parts, d.subarray(0, i)]).toString()));
        parts = [];
      }
      if (d.length) parts.push(d);
    });
  }
  take(m) {
    const p = m.id === undefined ? undefined : this.pending.get(m.id);
    if (!p) { this.waiters.get(m.method)?.(m.params); return; }
    this.pending.delete(m.id);
    if (m.error) p.reject(new Error(`${p.method}: ${m.error.message}`)); else p.resolve(m.result);
  }
  tell(message) { this.input.write(JSON.stringify(message) + this.end); }
  send(method, params = {}, more = {}) {
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject, method });
      this.tell({ id, method, params, ...more });
    });
  }
  async stop() { this.child.kill('SIGKILL'); await this.exited; }
}

// From sending the script that changes a color until the frame that shows it is here.
async function latency(name, cmd, args, format) {
  const b = new Peer(cmd, [...args, '--remote-debugging-pipe'], ['ignore', 'ignore', 'ignore', 'pipe', 'pipe'], [3, 4], '\0');
  try {
    const { browserContextId } = await b.send('Target.createBrowserContext');
    const { targetId } = await b.send('Target.createTarget', { url: 'about:blank', browserContextId });
    const { sessionId } = await b.send('Target.attachToTarget', { targetId, flatten: true });
    const send = (method, params) => b.send(method, params, { sessionId });
    await send('Page.enable');
    await send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
    const loaded = new Promise((r) => { b.waiters.set('Page.loadEventFired', r); });
    await send('Page.navigate', { url: pathToFileURL(CARD).href });
    await loaded;
    let got = () => {};
    b.waiters.set('Page.screencastFrame', (f) => {
      const now = performance.now();
      send('Page.screencastFrameAck', { sessionId: f.sessionId }).catch(() => {});
      got(now);
    });
    const frame = () => new Promise((r) => { got = r; });
    const first = frame();
    await send('Page.startScreencast', { format, everyNthFrame: 1 });
    await first;
    // Frames that show nothing new may follow the first one.
    await sleep(300);
    const t = [];
    for (let i = 0; i < changes; i++) {
      const next = frame(), from = performance.now();
      const r = await send('Runtime.evaluate', { expression: `document.querySelector('.card').style.background = 'rgb(${i + 1}, 200, 200)'` });
      if (r.exceptionDetails) throw new Error(r.exceptionDetails.text);
      t.push((await next) - from);
      // Longer than the frame rate's limit, which is not what is measured.
      await sleep(20);
    }
    t.sort((x, y) => x - y);
    console.log(`| ${name} | ${format} | ${at(t, 0.5).toFixed(2)} | ${at(t, 0.95).toFixed(2)} |`);
  } finally { await b.stop(); }
}

// A page that changes every 40 ms of its own time.
function changing() {
  const page = path.join(dir, 'changing.html');
  fs.writeFileSync(page, `${fs.readFileSync(CARD, 'utf8')}<script>let n = 0; setInterval(() => { document.querySelector('.card').style.background = 'rgb(' + (++n) + ', 200, 200)' }, 40)</script>`);
  return page;
}

// The MCP server and a function that calls its tools.
async function agent() {
  const b = new Peer(own, ['mcp'], ['pipe', 'pipe', 'ignore'], [0, 1], '\n');
  await b.send('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'perf', version: '1' } }, { jsonrpc: '2.0' });
  b.tell({ jsonrpc: '2.0', method: 'notifications/initialized' });
  const call = async (name, args) => {
    const r = await b.send('tools/call', { name, arguments: args }, { jsonrpc: '2.0' });
    const text = r.content.filter((c) => c.type === 'text').map((c) => c.text).join(' ');
    if (r.isError) throw new Error(`${name}: ${text}`);
    return text;
  };
  return { b, call };
}

// What the first actions of a recording take, one right after the other, while the encoder starts.
async function start(recorded) {
  const { b, call } = await agent();
  try {
    if (recorded) await call('video', { path: path.join(dir, 'a.mp4') });
    await call('open', { url: changing() });
    const t = [];
    for (let i = 0; i < 20; i++) {
      const from = performance.now();
      await call('advance', { ms: 40 });
      t.push(performance.now() - from);
    }
    const video = recorded ? (await call('video', {})).match(/[\d.]+ s in \d+ frames/)?.[0] : '';
    t.sort((x, y) => x - y);
    console.log(`| ${recorded ? 'recording' : 'not recording'} | ${at(t, 0.5).toFixed(2)} | ${at(t, 1).toFixed(2)} | ${video} |`);
  } finally { await b.stop(); }
}

// Five seconds of the page's own time, over MCP.
async function memory(what) {
  const recorded = what === 'recording';
  const { b, call } = await agent();
  const watch = spawn(tool('treemem'), ['-w', '2', String(b.child.pid)], { stdio: ['pipe', 'pipe', 'inherit'] });
  let peak = '';
  watch.stdout.on('data', (d) => { peak += d; });
  const watched = new Promise((r) => { watch.on('close', r); });
  try {
    if (recorded) await call('video', { path: path.join(dir, 'a.mp4') });
    await call('open', { url: changing() });
    if (what === 'screenshot') await call('screenshot', {});
    const from = performance.now();
    await call('advance', { ms: 5000 });
    const ms = performance.now() - from;
    const video = recorded ? (await call('video', {})).match(/[\d.]+ s in \d+ frames/)?.[0] : '';
    watch.stdin.end();
    await watched;
    const { bytes, privateBytes } = JSON.parse(peak);
    console.log(`| ${what} | ${(bytes / 1e6).toFixed(1)} | ${(privateBytes / 1e6).toFixed(1)} | ${ms.toFixed(0)} | ${video} |`);
  } finally { watch.stdin.end(); await b.stop(); }
}

try {
  if (wanted.includes('latency')) {
    console.log('| Browser | Format | Change to frame, median ms | 95th percentile ms |\n| --- | --- | ---: | ---: |');
    for (const format of ['jpeg', 'png']) await latency('nosferatab', own, [], format);
    if (!o['no-chrome']) {
      const exe = await fetchChromium('chrome-headless-shell');
      for (const format of ['jpeg', 'png']) await latency(`chrome-headless-shell ${PIN.version}`, exe, chromiumFlags(path.join(dir, `profile-${format}`)), format);
    }
  }
  if (wanted.includes('start')) {
    console.log('\n| First 20 actions | Median ms | Slowest ms | Video |\n| --- | ---: | ---: | --- |');
    for (let i = 0; i < Number(o.runs); i++) for (const recorded of [false, true]) await start(recorded);
  }
  if (wanted.includes('memory')) {
    console.log('\n| 5 s of page time | Peak MB | Private MB | Real ms | Video |\n| --- | ---: | ---: | ---: | --- |');
    for (let i = 0; i < Number(o.runs); i++) for (const what of ['nothing drawn', 'screenshot', 'recording']) await memory(what);
  }
  if (wanted.includes('encoder')) {
    console.log('\n| Settings | Peak MB | Private MB | Real ms | Video |\n| --- | ---: | ---: | ---: | --- |');
    const sets = [{}, { DELAY: 3 }, { FAST: 1 }, { REALTIME: 0 }, { SPEED: 1 }, { FAST: 1, REALTIME: 0 }, { FAST: 1, REALTIME: 0, DELAY: 3 }, { FAST: 1, REALTIME: 0, SPEED: 1 }];
    const jobs = [];
    for (let i = 0; i < Number(o.runs); i++) jobs.push(...sets);
    for (let i = jobs.length - 1; i > 0; i--) { const k = Math.floor(Math.random() * (i + 1)); [jobs[i], jobs[k]] = [jobs[k], jobs[i]]; }
    for (const s of jobs) {
      for (const k of ['DELAY', 'FAST', 'REALTIME', 'SPEED']) if (k in s) process.env[`NT_VT_${k}`] = String(s[k]); else delete process.env[`NT_VT_${k}`];
      console.log(JSON.stringify(s));
      await memory('recording');
      console.log(`file ${fs.statSync(path.join(dir, 'a.mp4')).size} bytes`);
    }
  }
} finally { fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5 }); }
