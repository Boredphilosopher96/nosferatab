#!/usr/bin/env node
// Uses each chart as a person would, in Chromium and in Nosferatab, and compares pictures, boxes, time and memory. See README.md.
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { parseArgs } from 'node:util';
import { fileURLToPath } from 'node:url';
import { chromiumFlags, fetchChromium } from '../../runner/lib/chromium.mjs';
import { OUT } from '../../runner/lib/paths.mjs';
import { decodePng, encodePng } from '../../runner/lib/png.mjs';
import { tool } from '../browsers.mjs';

const { values: o } = parseArgs({ options: {
  browser: { type: 'string' }, only: { type: 'string', default: 'recharts,d3,visx,highcharts' }, ticks: { type: 'string', default: '15' },
  'no-chrome': { type: 'boolean', default: false }, out: { type: 'string', default: path.join(OUT, 'charts') },
} });
const here = path.dirname(fileURLToPath(import.meta.url));
if (!fs.existsSync(path.join(here, 'node_modules'))) spawnSync('npm', ['ci', '--no-audit', '--no-fund'], { cwd: here, stdio: 'inherit' });
await import('./build.mjs');
const { chromium } = await import('playwright-core');
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.woff2': 'font/woff2' }, dist = path.join(here, 'dist');
const files = new Map(fs.readdirSync(dist).map((f) => [`/${f}`, fs.readFileSync(path.join(dist, f))]));
const server = http.createServer((q, a) => { const f = files.get(q.url); a.writeHead(f ? 200 : 404, { 'content-type': TYPES[path.extname(q.url)] ?? 'text/plain' }); a.end(f); });
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const site = `http://127.0.0.1:${server.address().port}`;

// Runs in the page. An update is the library's own work plus the layout that a script reading a box waits for.
const update = async (count) => {
  const all = [], js = [];
  for (let i = 1; i <= count; i++) {
    const t0 = performance.now();
    window.tick(i);
    const t1 = performance.now();
    document.querySelector('.card:last-child').getBoundingClientRect();
    js.push(t1 - t0);
    all.push(performance.now() - t0);
    await new Promise(requestAnimationFrame);
  }
  const mid = (l) => l.sort((a, b) => a - b)[l.length >> 1];
  return { js: mid(js), all: mid(all) };
};
const frame = (p) => p.evaluate(() => new Promise((r) => { requestAnimationFrame(() => requestAnimationFrame(r)); }));
const look = () => {
  const num = (b) => [b.x, b.y, b.width, b.height];
  return [...document.querySelectorAll('#root *')].map((e) => [e.tagName, ...num(e.getBoundingClientRect()), ...(e.getBBox && e.ownerSVGElement ? num(e.getBBox()) : [])]);
};
const round = (n) => Math.round(n * 10) / 10, mid = (l) => l.sort((a, b) => a - b)[l.length >> 1];

async function drive(name, exe) {
  const dir = path.join(o.out, name), profile = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-charts-')), found = {};
  fs.rmSync(dir, { recursive: true, force: true });
  fs.mkdirSync(dir, { recursive: true });
  const args = name === 'chromium' ? chromiumFlags(profile).filter((f) => !/user-data-dir|host-resolver|remote-debugging/.test(f)) : [];
  for (const kind of o.only.split(',')) {
    const host = await chromium.launchServer({ executablePath: exe, args }), pid = host.process().pid;
    const usage = () => JSON.parse(spawnSync(tool('treemem'), [String(pid)]).stdout);
    const row = found[kind] = { errors: [] };
    try {
      const page = await (await (await chromium.connect(host.wsEndpoint())).newContext({ viewport: { width: 1280, height: 800 } })).newPage();
      page.setDefaultTimeout(60000);
      page.on('pageerror', (e) => row.errors.push(String(e.stack ?? e).slice(0, 400)));
      const save = async (step) => {
        fs.writeFileSync(path.join(dir, `${kind}-${step}.png`), await page.screenshot());
        fs.writeFileSync(path.join(dir, `${kind}-${step}.json`), JSON.stringify(await page.evaluate(look)));
      };
      const timed = async (f) => { const t = performance.now(), v = await f(); return [performance.now() - t, v]; };
      row.load = (await timed(() => page.goto(`${site}/${kind}.html`)))[0];
      await page.evaluate(() => document.fonts.ready);
      await frame(page);
      await save('load');
      const c0 = usage().cpuMs, [, u] = await timed(() => page.evaluate(update, Number(o.ticks)));
      row.script = u.js; row.update = u.all; row.updateCpu = (usage().cpuMs - c0) / Number(o.ticks);
      await save('update');
      // A change, then a picture of it.
      const looks = [];
      for (let i = 0; i < 9; i++) { await page.evaluate((n) => window.tick(n), 100 + i); looks.push((await timed(() => page.screenshot()))[0]); }
      row.picture = mid(looks);
      const c1 = usage().cpuMs, moves = [];
      for (const [svg, y] of [[0, 0.5], [1, 0.45]]) {
        const b = await page.locator('.card').nth(svg).boundingBox();
        for (let i = 0; i < 25; i++) moves.push((await timed(() => page.mouse.move(b.x + b.width * (0.2 + i * 0.025), b.y + b.height * y)))[0]);
        await frame(page);
        await save(`hover${svg + 1}`);
      }
      row.hover = mid(moves); row.hoverCpu = (usage().cpuMs - c1) / 50;
      row.mb = usage().bytes / 1048576;
    } catch (e) { row.errors.push(e.message.split('\n')[0]); }
    await host.close().catch(() => {});
  }
  fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
  return found;
}

function compare(step) {
  const file = (who, kind) => path.join(o.out, who, `${step}.${kind}`);
  if (!['chromium', 'nosferatab'].every((w) => fs.existsSync(file(w, 'json')))) return '-';
  const [a, b] = ['chromium', 'nosferatab'].map((w) => decodePng(fs.readFileSync(file(w, 'png')))), mask = Buffer.alloc(a.data.length, 255);
  let pixels = 0, most = 0, boxes = 0, first = '';
  for (let k = 0; k < a.data.length; k += 4) {
    const d = Math.max(Math.abs(a.data[k] - b.data[k]), Math.abs(a.data[k + 1] - b.data[k + 1]), Math.abs(a.data[k + 2] - b.data[k + 2]));
    most = Math.max(most, d);
    if (d > 2) { pixels++; mask[k + 1] = mask[k + 2] = 0; }
  }
  fs.writeFileSync(path.join(o.out, `diff-${step}.png`), encodePng({ width: a.width, height: a.height, data: mask }));
  const [x, y] = ['chromium', 'nosferatab'].map((w) => JSON.parse(fs.readFileSync(file(w, 'json'))));
  for (let k = 0; k < Math.max(x.length, y.length); k++) {
    if (x[k] && y[k] && x[k].length === y[k].length && x[k].every((v, j) => (j ? Math.abs(v - y[k][j]) <= 1 / 64 : v === y[k][0]))) continue;
    boxes++;
    first ||= `, first ${k}: ${JSON.stringify(x[k])} -> ${JSON.stringify(y[k])}`;
  }
  return `${pixels} px (most ${most}), ${boxes} of ${x.length} boxes${first}`;
}

const all = {};
if (!o['no-chrome']) all.chromium = await drive('chromium', await fetchChromium('chrome-headless-shell'));
if (o.browser) all.nosferatab = await drive('nosferatab', path.resolve(o.browser));
const KEYS = [['load', 'Load'], ['script', 'Update, script only'], ['update', 'Update with layout'], ['updateCpu', 'CPU per update'], ['picture', 'Picture after a change'], ['hover', 'Move of the mouse'], ['hoverCpu', 'CPU per move'], ['mb', 'Memory MB']];
console.log(`| ms, Chromium / ours | ${KEYS.map(([, t]) => t).join(' | ')} |\n|${'---|'.repeat(KEYS.length + 1)}`);
for (const kind of o.only.split(',')) console.log(`| ${kind} | ${KEYS.map(([k]) => ['chromium', 'nosferatab'].map((w) => round(all[w]?.[kind]?.[k] ?? NaN)).join(' / ')).join(' | ')} |`);
for (const kind of o.only.split(',')) for (const step of ['load', 'update', 'hover1', 'hover2']) console.log(`${kind} ${step}: ${compare(`${kind}-${step}`)}`);
for (const [who, f] of Object.entries(all)) for (const [kind, r] of Object.entries(f)) if (r.errors.length) console.log(`${who} ${kind}, errors (${r.errors.length}): ${r.errors[0]}`);
fs.writeFileSync(path.join(o.out, 'report.json'), JSON.stringify(all, null, 1));
server.close();
