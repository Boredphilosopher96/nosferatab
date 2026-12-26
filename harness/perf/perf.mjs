#!/usr/bin/env node
// Compares Nosferatab with Chromium and Lightpanda. See README.md for what each number means.
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { execFile } from 'node:child_process';
import { promisify, parseArgs } from 'node:util';
import { buildMeter, quantile } from '../runner/lib/bench.mjs';
import { FIXTURES, OUT, PLATFORM } from '../runner/lib/paths.mjs';
import { env, fetchDemo, freePort, Page, Server, subjects } from './browsers.mjs';

const { values: o } = parseArgs({
  options: {
    browsers: { type: 'string', default: 'chrome,lightpanda,none' }, browser: { type: 'string' },
    only: { type: 'string' }, runs: { type: 'string', default: '15' }, sheets: { type: 'string', default: '' }, match: { type: 'string', default: '' }, out: { type: 'string', default: path.join(OUT, 'perf.json') },
  },
});
const runs = Number(o.runs);
const exec = promisify(execFile);
const median = (v) => quantile([...v].sort((a, b) => a - b), 0.5);
const round = (n) => Math.round(n * 100) / 100;
const MB = (b) => round(b / 1048576);


const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.jpg': 'image/jpeg', '.png': 'image/png', '.svg': 'image/svg+xml', '.woff2': 'font/woff2', '.ttf': 'font/ttf', '.gif': 'image/gif' };
// Answers from memory, so the server's disk reads don't count as the browser's time.
async function serve(roots) {
  const cache = new Map();
  const server = http.createServer((req, res) => {
    let p = decodeURIComponent(new URL(req.url, 'http://x').pathname);
    if (p.endsWith('/')) p += 'index.html';
    if (!cache.has(p)) {
      const [, name, ...rest] = p.split('/');
      const file = roots[name] && path.join(roots[name], ...rest);
      let body = file && !rest.includes('..') && fs.existsSync(file) ? fs.readFileSync(file) : null;
      // The crawl's pictures are on GitHub. Only browsers that load images would wait for it.
      if (body && name === 'demo' && rest[0] === 'amiibo' && p.endsWith('.json')) body = Buffer.from(body.toString().replace(/https:\/\/raw\.githubusercontent\.com[^"]*/g, '/demo/campfire-commerce/images/cart.png'));
      cache.set(p, body);
    }
    const body = cache.get(p);
    res.writeHead(body ? 200 : 404, { 'content-type': TYPES[path.extname(p)] ?? 'application/octet-stream', 'content-length': body?.length ?? 0 });
    res.end(body);
  });
  const port = await freePort();
  await new Promise((r) => server.listen(port, '127.0.0.1', r));
  return { url: `http://127.0.0.1:${port}`, close: () => server.close() };
}

async function meter(options, argv) {
  const { stdout } = await exec(buildMeter(), [...options, '--', ...argv], { maxBuffer: 1 << 24, env });
  const m = JSON.parse(stdout);
  if (m.timedOut || m.exitCode) throw new Error(`failed: ${argv.join(' ')}`);
  return m;
}
const temp = async (f) => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-perf-'));
  try { return await f(dir); } finally { fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5 }); }
};
async function repeat(n, f) {
  await f(); // fills the disk cache
  const all = [];
  for (let i = 0; i < n; i++) all.push(await f());
  return all;
}
const withServer = async (subject, f) => {
  const server = await Server.start(subject);
  try { return await f(server); } finally { await server.stop(); }
};

const CAMPFIRE_READY = "document.querySelector('#product-price').textContent.length > 0 && document.querySelectorAll('#product-reviews > div').length > 0";
const CAMPFIRE_READ = `JSON.stringify({ name: document.querySelector('#product-name').textContent, price: document.querySelector('#product-price').textContent,
  related: [...document.querySelectorAll('#product-related > div')].map((r) => r.querySelector('h4').textContent),
  reviews: [...document.querySelectorAll('#product-reviews > div')].map((r) => r.querySelector('p').textContent) })`;
async function campfire(page, base) {
  await page.create();
  await page.goto(`${base}/demo/campfire-commerce/`);
  await page.until(CAMPFIRE_READY);
  const r = JSON.parse(await page.eval(CAMPFIRE_READ));
  if (r.price !== '$244.99' || r.related.length !== 3 || r.reviews.length !== 3) throw new Error(`wrong page: ${JSON.stringify(r)}`);
}

const spread = (t) => { const s = [...t].sort((a, b) => a - b); return [round(quantile(s, 0.5)), round(quantile(s, 0.95))]; };

const DOM_WORK = `(() => {
  const time = (f) => { const t = performance.now(); f(); return performance.now() - t; };
  const root = document.body.appendChild(document.createElement('div')), out = {};
  out.build = time(() => { for (let i = 0; i < 20000; i++) { const d = document.createElement('div'); d.className = 'row r' + i % 10; d.setAttribute('data-i', i);
    d.appendChild(document.createElement('span')).textContent = 'Item ' + i; root.appendChild(d); } });
  let n = 0;
  out.getters = time(() => { for (let k = 0; k < 20; k++) for (let e = root.firstChild; e; e = e.nextSibling) n += e.nodeType; });
  out.select = time(() => { for (let k = 0; k < 50; k++) n += root.querySelectorAll('.r3 > span').length; });
  out.parse = time(() => { root.innerHTML = root.innerHTML; });
  out.script = time(() => { let s = 0; for (let j = 0; j < 100; j++) for (let i = 0; i < 100000; i++) s = (s + i * 7) % 1000003; n += s; });
  out.n = n; root.remove(); return JSON.stringify(out);
})()`;

const STYLE_WORK = fs.readFileSync(new URL('styles.js', import.meta.url), 'utf8').replace(/^(\/\/.*\n)+/, '').trim();

const PAGE_1000 = `(() => { document.head.appendChild(document.createElement('style')).textContent = '.i{display:flex;padding:4px;border:1px solid #ccc}.i.on{padding:12px;background:#fc0}';
  for (let i = 0; i < 500; i++) { const d = document.createElement('div'); d.className = 'i'; d.appendChild(document.createElement('b')).textContent = 'Row ' + i; document.body.appendChild(d); } return document.querySelectorAll('.i').length; })()`;

// Memory of 1, 10 and 50 open pages, each in its own context, two seconds after loading.
const many = (s, load) => withServer(s, async (server) => {
  const out = {}, open = [];
  const settle = () => new Promise((r) => setTimeout(r, 2000));
  out.idleMB = MB((await server.memory()).bytes);
  for (const n of [1, 10, 50]) {
    while (open.length < n) { const p = await Page.open(server); await load(p); open.push(p); }
    await settle();
    const m = await server.memory();
    out[`pages${n}MB`] = MB(m.bytes);
    out[`pages${n}PrivateMB`] = MB(m.privateBytes);
  }
  out.perPageMB = round((out.pages50MB - out.pages10MB) / 40);
  for (const p of open) p.close();
  return out;
});

const suites = {
  // Start until the first CDP answer is possible.
  async ready(s) {
    const t = await repeat(runs, () => temp(async (dir) => {
      const port = await freePort(), t0 = performance.now();
      const [cmd, ...args] = s.serve(port, dir);
      const { spawn } = await import('node:child_process');
      const child = spawn(cmd, args, { stdio: 'ignore', env, detached: true });
      const net = await import('node:net');
      for (;;) {
        const ok = await new Promise((r) => { const c = net.connect(port, '127.0.0.1', () => { c.destroy(); r(true); }); c.on('error', () => r(false)); });
        if (ok) break;
        if (performance.now() - t0 > 15000) throw new Error('never ready');
      }
      const ms = performance.now() - t0;
      process.kill(-child.pid, 'SIGKILL');
      await new Promise((r) => child.on('exit', r));
      return ms;
    }));
    return { readyMs: round(median(t)) };
  },
  // One command: start, load one page with its scripts, print the DOM, exit.
  async oneshot(s, base) {
    const url = `${base}/demo/campfire-commerce/`;
    const t = await repeat(runs, () => temp((dir) => meter([], s.dump(url, dir))));
    const m = await repeat(5, () => temp((dir) => meter(['--memory'], s.dump(url, dir))));
    return { exitMs: round(median(t.map((x) => x.exitMs))), peakMB: MB(median(m.map((x) => x.peakBytes))) };
  },
  // One command: start, load, draw 1280x720, write the PNG.
  async screenshot(s, base) {
    if (!s.shot) return null;
    const out = {};
    for (const [name, url] of [['blank', 'fixtures/00-bench/blank.html'], ['card', 'fixtures/00-bench/card.html'], ['campfire', 'demo/campfire-commerce/']]) {
      const go = (options) => temp((dir) => meter([...options, '--file', path.join(dir, s.shotFile ?? 'shot.png')], s.shot(`${base}/${url}`, dir)));
      out[`${name}Ms`] = round(median((await repeat(runs, () => go([]))).map((x) => x.fileMs)));
      out[`${name}PeakMB`] = MB(median((await repeat(5, () => go(['--memory']))).map((x) => x.peakBytes)));
    }
    return out;
  },
  // Lightpanda's published single page benchmark: 100 loads, each in a new context.
  campfire: (s, base) => withServer(s, async (server) => {
    const page = await Page.open(server), t = [];
    const stop = server.watch();
    for (let i = 0; i < 100; i++) {
      const t0 = performance.now();
      await campfire(page, base);
      await page.destroy();
      t.push(performance.now() - t0);
    }
    const peak = await stop();
    page.close();
    return { loadMs: round(median(t)), loadP95Ms: spread(t)[1], meanMs: round(t.reduce((a, b) => a + b) / t.length), peakMB: MB(peak.bytes), privateMB: MB(peak.privateBytes), cpuMsPerLoad: round(peak.cpuMs / 100), processes: peak.processes };
  }),
  // Lightpanda's published crawl, on the local copy: every page of the site, several at a time.
  async crawl(s, base) {
    const files = fs.readdirSync(path.join(fetchDemo(), 'amiibo')).filter((f) => f.endsWith('.html'));
    const out = { pages: files.length };
    for (const pool of [1, 10]) {
      Object.assign(out, await withServer(s, async (server) => {
        const queue = [...files], stop = server.watch(), t0 = performance.now();
        await Promise.all(Array.from({ length: pool }, async () => {
          const page = await Page.open(server);
          await page.create();
          for (let f; (f = queue.pop());) {
            await page.goto(`${base}/demo/amiibo/${f}`);
            await page.until("document.querySelectorAll('#nav a').length === 2");
          }
          page.close();
        }));
        const ms = performance.now() - t0, peak = await stop();
        return { [`pool${pool}MsPerPage`]: round(ms / files.length), [`pool${pool}PeakMB`]: MB(peak.bytes), [`pool${pool}CpuMsPerPage`]: round(peak.cpuMs / files.length) };
      }));
    }
    return out;
  },
  many: (s, base) => many(s, (page) => campfire(page, base)),
  // The same with a static page that needs no requests from scripts, but has a style sheet and a web font.
  cards: (s, base) => many(s, async (page) => { await page.create(); await page.goto(`${base}/fixtures/00-bench/card.html`); }),
  // The agent's loop on one open page: change a class, then ask for a box or for pixels.
  update: (s, base) => withServer(s, async (server) => {
    const page = await Page.open(server);
    await page.create();
    await page.goto(`${base}/fixtures/00-bench/blank.html`);
    await page.eval(PAGE_1000);
    const loop = async (n, f) => { const t = []; for (let i = 0; i < n + 10; i++) { const t0 = performance.now(); await f(i); if (i >= 10) t.push(performance.now() - t0); } return round(median(t)); };
    const out = { evaluateMs: await loop(300, () => page.eval('1')) };
    out.changeAndMeasureMs = await loop(300, (i) => page.eval(`document.querySelectorAll('.i')[${i % 20}].classList.toggle('on'); document.body.lastElementChild.getBoundingClientRect().top`));
    out.layoutMs = round(await page.eval(`(() => { const e = document.querySelectorAll('.i')[3], l = document.body.lastElementChild; let s = 0; const t = performance.now();
      for (let i = 0; i < 200; i++) { e.classList.toggle('on'); s += l.getBoundingClientRect().top; } return (performance.now() - t) / 200; })()`));
    if (s.pixels) {
      await page.send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
      out.changeAndScreenshotMs = await loop(60, async (i) => {
        await page.eval(`document.querySelectorAll('.i')[${i % 20}].classList.toggle('on')`);
        await page.send('Page.captureScreenshot', { format: 'png' });
      });
    }
    page.close();
    return out;
  }),
  // Everything an agent waits for, one step at a time, as median and 95th percentile.
  steps: (s, base) => withServer(s, async (server) => {
    const t = {}, n = runs * 10;
    const step = async (name, f) => { const t0 = performance.now(); const r = await f(); (t[name] ??= []).push(performance.now() - t0); return r; };
    const url = `${base}/fixtures/00-bench/card.html`;
    const real = s.id !== 'none';
    for (let i = -5; i < n; i++) {
      if (i === 0) for (const k in t) delete t[k]; // the first five warm up
      const page = await step('connect', () => Page.open(server));
      await step('open', () => page.create());
      await step('navigate', () => page.goto(url));
      await step('evaluate', () => page.eval('1'));
      await page.eval("document.querySelector('button').addEventListener('click', (e) => { e.target.textContent = 'Opened'; e.target.closest('.card').style.width = '300px' }); 1");
      const at = real ? JSON.parse(await page.eval("(() => { const r = document.querySelector('button').getBoundingClientRect(); return JSON.stringify([r.x + r.width / 2, r.y + r.height / 2]) })()")) : [1, 1];
      await step('clickToResult', async () => {
        const mouse = (type) => page.send('Input.dispatchMouseEvent', { type, x: at[0], y: at[1], button: 'left', clickCount: 1 });
        await Promise.all([mouse('mousePressed'), mouse('mouseReleased')]);
        const r = await page.eval("document.querySelector('button').textContent");
        if (real && r !== 'Opened') throw new Error(`the click did not arrive: ${r}`);
      });
      await step('styleLookup', () => page.eval("(() => { const c = getComputedStyle(document.querySelector('button')); return [c.color, c.padding, c.width, c.fontSize].join() })()"));
      await step('close', () => page.destroy());
      page.close();
    }
    return Object.fromEntries(Object.entries(t).flatMap(([k, v]) => { const [m, p] = spread(v); return [[`${k}Ms`, m], [`${k}P95Ms`, p]]; }));
  }),
  // Video: change the page, and wait until the frame that shows it has arrived over the screencast. Without a
  // rest in between this finds the limit of 60 frames a second, which both keep, and not the work of a frame.
  video: (s, base) => (s.pixels ? withServer(s, async (server) => {
    const page = await Page.open(server), t = [];
    await page.create();
    await page.send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
    await page.goto(`${base}/fixtures/00-bench/card.html`);
    let frame = page.event('Page.screencastFrame');
    await page.send('Page.startScreencast', { format: 'png', everyNthFrame: 1 });
    const ack = async () => { const f = await frame; frame = page.event('Page.screencastFrame'); await page.send('Page.screencastFrameAck', { sessionId: f.sessionId }); };
    await ack();
    // Frames that show nothing new may follow the first one.
    await new Promise((r) => setTimeout(r, 300));
    const change = async (i, blue) => {
      const t0 = performance.now();
      await page.eval(`document.querySelector('.card').style.background = 'rgb(${i + 1}, 200, ${blue})'`);
      await ack();
      return performance.now() - t0;
    };
    for (let i = 0; i < 120; i++) t.push(await change(i, 200));
    const rested = [];
    for (let i = 0; i < 60; i++) {
      await new Promise((r) => setTimeout(r, 25));
      rested.push(await change(i, 100));
    }
    page.close();
    const [m, p] = spread(t), [one, oneP95] = spread(rested);
    return { frameMs: m, frameP95Ms: p, framesPerSecond: round(1000 / m), changeToFrameMs: one, changeToFrameP95Ms: oneP95 };
  }) : null),
  // DOM and script work inside the page, with nothing drawn. Best of 5.
  dom: (s, base) => withServer(s, async (server) => {
    const page = await Page.open(server);
    await page.create();
    await page.goto(`${base}/fixtures/00-bench/blank.html`);
    const all = [];
    for (let i = 0; i < 5; i++) all.push(JSON.parse(await page.eval(DOM_WORK)));
    page.close();
    return Object.fromEntries(['build', 'getters', 'select', 'parse', 'script'].map((k) => [`${k}Ms`, round(Math.min(...all.map((a) => a[k])))]));
  }),
};

suites.styles = (s, base) => withServer(s, async (server) => {
  const page = await Page.open(server);
  await page.create();
  await page.goto(`${base}/fixtures/00-bench/blank.html`);
  const sheets = Object.fromEntries(o.sheets.split(',').filter(Boolean).map((f) => [path.basename(f), fs.readFileSync(f, 'utf8')]));
  const all = JSON.parse(await page.eval(`(${STYLE_WORK})(${JSON.stringify(sheets)}, ${JSON.stringify(o.match)})`));
  page.close();
  delete all.sink;
  return Object.fromEntries(Object.entries(all).map(([k, v]) => [k, Number(v.toPrecision(3))]));
});

const wanted = o.only?.split(',') ?? Object.keys(suites);
const web = await serve({ demo: fetchDemo(), fixtures: FIXTURES });
const result = { platform: PLATFORM, cpu: os.cpus()[0]?.model, cores: os.cpus().length, os: os.release(), load: os.loadavg(), runs, date: new Date().toISOString(), browsers: {} };
for (const s of await subjects(o.browsers.split(','), o.browser)) {
  const r = (result.browsers[s.name] = {});
  for (const name of wanted) {
    if (s.only && !s.only.includes(name)) continue;
    try { r[name] = await suites[name](s, web.url); } catch (e) { r[name] = { error: e.message }; }
    console.error(s.id, name, JSON.stringify(r[name]));
  }
}
web.close();
fs.mkdirSync(path.dirname(o.out), { recursive: true });
fs.writeFileSync(o.out, `${JSON.stringify(result, null, 1)}\n`);
const names = Object.keys(result.browsers), rows = [];
for (const suite of wanted) {
  const keys = new Set(names.flatMap((n) => Object.keys(result.browsers[n][suite] ?? {})));
  for (const k of keys) rows.push(`| ${suite} ${k} | ${names.map((n) => result.browsers[n][suite]?.[k] ?? '-').join(' | ')} |`);
}
console.log([`| Metric | ${names.join(' | ')} |`, `| --- |${' ---: |'.repeat(names.length)}`, ...rows].join('\n'));
process.exit(0);
