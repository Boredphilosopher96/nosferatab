#!/usr/bin/env node
// Uses the dashboard as an agent would, in Chromium and in Nosferatab, and compares every step. See README.md.
import fs from 'node:fs';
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
  browser: { type: 'string' }, rows: { type: 'string', default: '100000' }, runs: { type: 'string', default: '1' },
  only: { type: 'string' }, 'no-chrome': { type: 'boolean', default: false }, 'no-worker': { type: 'boolean', default: false },
  motion: { type: 'boolean', default: false }, soak: { type: 'string', default: '0' }, out: { type: 'string', default: path.join(OUT, 'dashboard') },
} });
const here = path.dirname(fileURLToPath(import.meta.url));
if (!fs.existsSync(path.join(here, 'node_modules'))) spawnSync('npm', ['ci', '--no-audit', '--no-fund'], { cwd: here, stdio: 'inherit' });
await import('./build.mjs');
import { spawn } from 'node:child_process';
import http from 'node:http';
import { fetchDemo } from '../browsers.mjs';
const { chromium } = await import('playwright-core');
const { start } = await import('./server.mjs');
const site = await start();
fs.mkdirSync(o.out, { recursive: true });

const address = `${site.url}?rows=${o.rows}${o['no-worker'] ? '&worker=0' : ''}${o.motion ? '&motion=1' : ''}`;
const button = (p, name) => p.getByRole('button', { name, exact: true });
const chart = (p, name) => p.getByRole('img', { name });
const scroller = (p) => p.getByRole('table', { name: 'Pages' });
const middle = async (at, x = 0.5, y = 0.5) => { const b = await at.boundingBox(); return [b.x + b.width * x, b.y + b.height * y]; };
const wheel = async (p, at, times, dy) => {
  await p.mouse.move(...await middle(at));
  for (let i = 0; i < times; i++) { await p.mouse.wheel(0, dy); await frame(p); }
};
const frame = (p) => p.evaluate(() => new Promise((r) => { requestAnimationFrame(() => requestAnimationFrame(r)); }));
// The app says itself when it has caught up. Then two frames, so that charts and observers have run.
const settled = async (p) => {
  await p.waitForFunction(() => document.querySelector('output')?.textContent === 'ready');
  await frame(p);
};

// Waits until the number of rows above the table is right.
const count = (p, wanted) => p.waitForFunction(([f, all]) => {
  const n = Number(document.querySelector('.report h2 small').textContent.match(/([\d,]+) rows/)[1].replaceAll(',', ''));
  return new Function(`return ${f}`)()(n, all);
}, [String(wanted), Number(o.rows)]);

const STEPS = [
  ['load', async (p) => { await p.goto(address); }],
  ['hover the traffic chart', async (p) => { await p.mouse.move(...await middle(chart(p, 'Traffic by day'), 0.4)); }],
  ['move along the chart, 20 points', async (p) => { for (let i = 0; i < 20; i++) { await p.mouse.move(...await middle(chart(p, 'Traffic by day'), 0.2 + i * 0.03)); await frame(p); } }],
  ['filter by source', async (p) => { await button(p, 'google').click(); }],
  ['pick a date range', async (p) => { await button(p, 'Last 90 days ▾').click(); await p.getByRole('menuitem', { name: 'Last 7 days' }).click(); }],
  ['back to all data', async (p) => { await button(p, 'Last 7 days ▾').click(); await p.getByRole('menuitem', { name: 'Last 90 days' }).click(); await settled(p); await button(p, 'google').click(); }],
  ['sort the table', async (p) => { await p.getByRole('columnheader', { name: 'Users' }).click(); }],
  ['scroll the table, 20 turns of the wheel', async (p) => { await wheel(p, scroller(p), 20, 400); }],
  ['jump to the middle of the table', async (p) => { await scroller(p).evaluate((e) => { e.scrollTop = e.scrollHeight / 2; }); }],
  ['select a row', async (p) => { await p.getByRole('checkbox').nth(10).click(); }],
  ['search', async (p) => { await p.getByLabel('Search pages').click(); await p.keyboard.type('guide'); await count(p, (n, all) => n < all); }],
  ['clear the search', async (p) => { for (let i = 0; i < 5; i++) await p.keyboard.press('Backspace'); await count(p, (n, all) => n === all); }],
  ['switch to dark', async (p) => { await button(p, 'Dark').click(); }],
  ['switch back', async (p) => { await button(p, 'Dark').click(); }],
  ['scroll to the last charts', async (p) => { await p.evaluate(() => scrollTo(0, 1e6)); await p.waitForFunction(() => !document.querySelector('.wait')); }],
  ['open live view', async (p) => { await p.evaluate(() => scrollTo(0, 0)); await button(p, 'Realtime').click(); }],
  ['20 live updates', async (p) => { for (let i = 1; i <= 20; i++) { await button(p, 'Next second').click(); await p.getByText(`Second ${i}`, { exact: true }).waitFor(); await frame(p); } }],
  // The grid gives its scroll bar a height at once or 100 ms later, whichever of a frame and a timer comes first.
  ['open AG Grid', async (p) => { await button(p, 'Explorer').click(); await p.locator('.ag-row').first().waitFor(); await p.waitForFunction(() => document.querySelector('.ag-body-horizontal-scroll').offsetHeight); }],
  ['scroll AG Grid, 20 turns', async (p) => { await wheel(p, p.locator('.ag-body-viewport'), 20, 400); }],
  ['sort AG Grid', async (p) => { await p.locator('.ag-header-cell[col-id="users"] .ag-header-cell-label').click(); }],
  ['open 30 segments', async (p) => { await button(p, 'Segments').click(); }],
  ['filter 30 segments', async (p) => { await button(p, 'mobile').click(); }],
  ['back to the overview', async (p) => { await button(p, 'all').click(); await settled(p); await button(p, 'Overview').click(); }],
];


// Local measurement, not committed: a whole Playwright session from the start of the browser to its end.
const demo = fetchDemo(), files = new Map(), TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.jpg': 'image/jpeg', '.png': 'image/png', '.gif': 'image/gif' };
const shop = http.createServer((q, r) => {
  let p = decodeURIComponent(new URL(q.url, 'http://x').pathname); if (p.endsWith('/')) p += 'index.html';
  if (!files.has(p)) { const f = path.join(demo, p); files.set(p, !p.includes('..') && fs.existsSync(f) ? fs.readFileSync(f) : null); }
  const b = files.get(p); r.writeHead(b ? 200 : 404, { 'content-type': TYPES[path.extname(p)] ?? 'application/octet-stream', 'content-length': b?.length ?? 0 }); r.end(b);
});
await new Promise((r) => shop.listen(0, '127.0.0.1', r));
const shopUrl = `http://127.0.0.1:${shop.address().port}/campfire-commerce/`;
const SCRIPTS = {
  async short(page, out) {
    await page.goto(shopUrl);
    await page.waitForFunction(() => document.querySelector('#product-price').textContent === '$244.99' && document.querySelectorAll('#product-reviews > div').length === 3);
    await page.evaluate(() => { window.clicks = []; addEventListener('click', (e) => { clicks.push(e.target.textContent); }); });
    const names = ['Home', 'Products', 'About', 'Contact', 'Account'];
    for (let i = 0; i < 10; i++) {
      await page.locator('#MenuItems').getByRole('link', { name: names[i % 5], exact: true }).click();
      const got = await page.evaluate(() => [clicks.length, clicks.at(-1)]);
      if (got[0] !== i + 1 || got[1] !== names[i % 5]) throw new Error(`click ${i}: ${got}`);
    }
    const png = await page.screenshot(); out.pngBytes = png.length;
  },
  async dashboard(page, out) {
    await page.addInitScript(() => Object.defineProperty(Navigator.prototype, 'platform', { get: () => 'MacIntel', configurable: true }));
    out.steps = {}; out.errors = [];
    for (const [title, act] of STEPS) {
      const t = performance.now();
      try { await act(page); await settled(page); } catch (e) { out.errors.push(`${title}: ${e.message.split('\n')[0]}`); }
      out.steps[title] = performance.now() - t;
      await page.screenshot();
    }
  },
};
const { launch } = { launch: (exe, who, profile) => chromium.launchServer({ executablePath: exe, args: who === 'chromium' ? chromiumFlags(profile).filter((f) => !/user-data-dir|host-resolver|remote-debugging/.test(f)) : [] }) };
async function once(what, who, exe) {
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-ses-')), out = {}, t0 = performance.now();
  const server = await launch(exe, who, profile);
  const watch = spawn(tool('treemem'), ['-w', '5', String(server.process().pid)], { stdio: ['pipe', 'pipe', 'inherit'] });
  let said = ''; watch.stdout.on('data', (d) => { said += d; }); const done = new Promise((r) => watch.on('close', r));
  try {
    const browser = await chromium.connect(server.wsEndpoint());
    out.startMs = performance.now() - t0;
    const page = await (await browser.newContext({ viewport: { width: 1440, height: 1000 } })).newPage();
    page.setDefaultTimeout(8000);
    await SCRIPTS[what](page, out);
    watch.stdin.end(); await done;
    const t1 = performance.now(); await browser.close(); await server.close();
    out.closeMs = performance.now() - t1; out.totalMs = performance.now() - t0;
    out.peakMB = JSON.parse(said).bytes / 1048576;
  } finally { watch.stdin.end(); await server.close().catch(() => {}); fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 }); }
  return out;
}
const exes = { ours: path.resolve(o.browser), chromium: await fetchChromium('chrome-headless-shell') }, all = {};
const mid = (v) => [...v].sort((a, b) => a - b)[v.length >> 1];
for (const what of ['short', 'dashboard']) {
  for (const who of ['ours', 'chromium']) await once('short', who, exes[who]);
  for (let i = 0; i < Number(o.runs); i++) for (const who of i % 2 ? ['chromium', 'ours'] : ['ours', 'chromium']) ((all[what] ??= {})[who] ??= []).push(await once(what, who, exes[who]));
  for (const [who, r] of Object.entries(all[what])) {
    console.log(what, who, ['totalMs', 'startMs', 'closeMs', 'peakMB'].map((k) => `${k} ${mid(r.map((x) => x[k])).toFixed(1)} (${r.map((x) => x[k].toFixed(1)).join(', ')})`).join(' | '));
    if (r[0].errors) console.log('  errors:', r.map((x) => x.errors.length).join(', '), JSON.stringify([...new Set(r.flatMap((x) => x.errors))]));
  }
}
if (all.dashboard) for (const t of Object.keys(all.dashboard.ours[0].steps)) console.log(`${t} | ${['ours', 'chromium'].map((w) => mid(all.dashboard[w].map((x) => x.steps[t])).toFixed(1)).join(' | ')}`);
fs.writeFileSync(path.join(o.out, 'sessions.json'), JSON.stringify(all, null, 1));
shop.close(); site.stop();
