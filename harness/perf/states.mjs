// Which state of the machine makes screencast frames slow. For one measurement, not for main.
// Every combination of pause, threads and scheduling runs in short processes, in random order.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawn } from 'node:child_process';
import { fileURLToPath, pathToFileURL } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const CARD = path.join(HERE, '../fixtures/00-bench/card.html');
const own = path.resolve(process.argv[2]), rounds = Number(process.argv[3] ?? 4), FRAMES = 30;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const at = (list, share) => { const s = [...list].sort((a, b) => a - b); return s[Math.min(s.length - 1, Math.floor(s.length * share))]; };
const say = (cmd, args) => { try { return execFileSync(cmd, args, { stdio: ['ignore', 'pipe', 'ignore'] }).toString().trim(); } catch { return '?'; } };
let dir;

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


async function run(o) {
  dir = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-states-'));
  delete process.env.NT_MODE;
  delete process.env.BLOOD_THREADS;
  if (o.mode !== 'none') process.env.NT_MODE = o.mode;
  if (o.threads) process.env.BLOOD_THREADS = String(o.threads);
  const b = new Peer(own, ['--remote-debugging-pipe'], ['ignore', 'ignore', 'ignore', 'pipe', 'pipe'], [3, 4], '\0');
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
      got(performance.now());
      send('Page.screencastFrameAck', { sessionId: f.sessionId }).catch(() => {});
    });
    const frame = () => new Promise((r) => { got = r; });
    const first = frame();
    await send('Page.startScreencast', { format: 'jpeg', everyNthFrame: 1 });
    await first;
    await sleep(100);
    const total = [], idle = [];
    for (let i = 0; i < FRAMES; i++) {
      await sleep(o.pause);
      const next = frame(), from = performance.now();
      await send('Runtime.evaluate', { expression: `document.querySelector('.card').style.background = 'rgb(${i + 1}, 200, 200)'` });
      total.push((await next) - from);
      const again = performance.now();
      await send('Runtime.evaluate', { expression: '1' });
      idle.push(performance.now() - again);
    }
    await sleep(50);
    const frames = fs.readFileSync(path.join(dir, 'trace-true.txt'), 'utf8').trim().split('\n').slice(1, FRAMES + 1).map((l, i) => {
      const f = { total: total[i], idle: idle[i] };
      for (const [, k, v] of l.split(' [')[0].matchAll(/ (\w+) ([\d.]+)/g)) f[k] = Number(v);
      return f;
    });
    let cores = [];
    try { cores = fs.readFileSync(path.join(dir, 'cores.txt'), 'utf8').trim().split('\n'); } catch { /* only macOS tells */ }
    return { ...o, load: os.loadavg()[0], frames, notes: cores.filter((l) => !/^(main|worker) /.test(l)), main: cores.filter((l) => l.startsWith('main ')).map((l) => Number(l.slice(5))), worker: cores.filter((l) => l.startsWith('worker ')).map((l) => Number(l.slice(7))) };
  } finally {
    await b.stop();
    fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5 });
  }
}

const efficiency = Number(say('sysctl', ['-n', 'hw.perflevel1.logicalcpu'])) || 0;
console.log(`efficiency cores ${efficiency}, load ${os.loadavg().map((x) => x.toFixed(1)).join(' ')}, ${say('sh', ['-c', 'pmset -g | grep -i powermode'])}, ${say('sh', ['-c', 'pmset -g batt | head -1'])}`);
const jobs = [];
for (let r = 0; r < rounds; r++) for (const pause of [17, 60, 250]) for (const threads of [0, 2]) for (const mode of ['none', 'qos', 'realtime']) jobs.push({ pause, threads, mode });
for (let i = jobs.length - 1; i > 0; i--) { const k = Math.floor(Math.random() * (i + 1)); [jobs[i], jobs[k]] = [jobs[k], jobs[i]]; }
const runs = [];
for (const j of jobs) runs.push(await run(j));

const share = (list, test) => (list.length ? `${Math.round(100 * list.filter(test).length / list.length)}%` : '-');
const row = (name, rs) => {
  const f = rs.flatMap((r) => r.frames), of = (k) => at(f.map((x) => x[k]), 0.5);
  const cells = [f.length, of('total').toFixed(2), at(f.map((x) => x.total), 0.95).toFixed(2), of('idle').toFixed(2), of('command'), of('update'), of('raster'), of('woke'), of('drawing'), of('done'),
    share(rs.flatMap((r) => r.main), (c) => c < efficiency), share(rs.flatMap((r) => r.worker), (c) => c < efficiency)];
  console.log(`| ${name} | ${cells.join(' | ')} |`);
};
console.log('| pause, threads, mode | frames | median ms | p95 ms | empty command ms | command us | update us | raster us | MHz on waking | MHz drawing | MHz after | main on E cores | workers on E cores |');
console.log(`|${' --- |'.repeat(13)}`);
for (const pause of [17, 60, 250]) for (const threads of [0, 2]) for (const mode of ['none', 'qos', 'realtime']) row(`${pause} ms, ${threads || 'default'}, ${mode}`, runs.filter((r) => r.pause === pause && r.threads === threads && r.mode === mode));
for (const pause of [17, 60, 250]) row(`${pause} ms, all`, runs.filter((r) => r.pause === pause));
for (const mode of ['none', 'qos', 'realtime']) row(`all, ${mode}`, runs.filter((r) => r.mode === mode));
console.log('\nBy the speed at which drawing began:');
for (const mode of ['none', 'qos', 'realtime']) for (const [low, high] of [[0, 1000], [1000, 1600], [1600, 2200], [2200, 2800], [2800, 9999]]) {
  const all = runs.filter((r) => r.mode === mode).flatMap((r) => r.frames), f = all.filter((x) => x.drawing >= low && x.drawing < high);
  if (f.length) console.log(`${mode}, ${low} to ${high} MHz: ${share(all, (x) => x.drawing >= low && x.drawing < high)} of frames, median ${at(f.map((x) => x.total), 0.5).toFixed(2)} ms`);
}
console.log(`\n${[...new Set(runs.flatMap((r) => r.notes.map((n) => `${r.mode}: ${n}`)))].join('\n')}`);
console.log('\nEach process in the order they ran: pause/threads/mode load medians');
for (const r of runs) console.log(`${r.pause}/${r.threads}/${r.mode} ${r.load.toFixed(1)} ${at(r.frames.map((f) => f.total), 0.5).toFixed(2)} ms ${at(r.frames.map((f) => f.drawing), 0.5)} MHz`);
