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
  only: { type: 'string' }, steps: { type: 'string', default: 'main' }, 'no-chrome': { type: 'boolean', default: false }, 'no-worker': { type: 'boolean', default: false },
  motion: { type: 'boolean', default: false }, soak: { type: 'string', default: '0' }, out: { type: 'string', default: path.join(OUT, 'dashboard') },
} });
const here = path.dirname(fileURLToPath(import.meta.url));
if (!fs.existsSync(path.join(here, 'node_modules'))) spawnSync('npm', ['ci', '--no-audit', '--no-fund'], { cwd: here, stdio: 'inherit' });
await import('./build.mjs');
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

const MAIN = [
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

// Holds the mouse down on one place and lets go at another, `n` moves later.
const drag = async (p, [x, y], [toX, toY], n = 12) => {
  await p.mouse.move(x, y); await p.mouse.down();
  for (let i = 1; i <= n; i++) { await p.mouse.move(x + ((toX - x) * i) / n, y + ((toY - y) * i) / n); await frame(p); }
};
const header = (p, name) => p.getByRole('columnheader', { name }).locator('.grip');
const sizer = (p, name) => p.getByRole('separator', { name: `Size ${name}` });
const sheet = (p) => p.getByRole('table', { name: 'Pages by revenue' });
const by = async (at, dx, dy = 0) => { const [x, y] = await middle(at); return [[x, y], [x + dx, y + dy]]; };

const ANALYSIS = [
  ['load', async (p) => { await p.goto(address); }],
  ['open the analysis', async (p) => { await button(p, 'Analysis').click(); await p.locator('.recharts-brush').waitFor(); }],
  ['point at the trend', async (p) => { await p.mouse.move(...await middle(chart(p, 'Trend by device'), 0.45, 0.4)); await p.locator('.recharts-tooltip-wrapper').first().waitFor(); }],
  ['move along the trend, 20 points', async (p) => { for (let i = 0; i < 20; i++) { await p.mouse.move(...await middle(chart(p, 'Trend by device'), 0.2 + i * 0.03, 0.4)); await frame(p); } }],
  ['point at a bar', async (p) => { await p.mouse.move(...await middle(chart(p, 'Countries'), 0.35, 0.3)); }],
  ['show less of the trend with its brush', async (p) => { await drag(p, ...await by(p.locator('.recharts-brush-traveller').first(), 150)); await p.mouse.up(); await p.mouse.move(5, 5); }],
  ['open the calendar', async (p) => { await button(p, 'Jan 1 – Mar 31').click(); }],
  ['pick the first day', async (p) => { await p.locator('[data-day="2026-01-12"] button').click(); }],
  ['pick the last day', async (p) => { await p.locator('[data-day="2026-02-20"] button').click(); }],
  ['next month', async (p) => { await p.locator('.rdp-button_next').click(); }],
  ['apply the dates', async (p) => { await button(p, 'Apply').click(); }],
  ['open the countries', async (p) => { await p.locator('.tools').getByRole('button', { name: 'Country' }).click(); }],
  ['find a country', async (p) => { await p.getByLabel('Find a country').click(); await p.keyboard.type('an'); }],
  ['choose two', async (p) => { for (let i = 0; i < 2; i++) await p.locator('.pop li input').nth(i).click(); }],
  ['close with Escape', async (p) => { await p.keyboard.press('Escape'); }],
  ['open the measures', async (p) => { await p.getByRole('combobox', { name: 'Measure' }).click(); }],
  // The list moves its focus in a timer. In Chromium a key that follows at once often comes before that.
  ['choose revenue with the keys', async (p) => { for (const k of ['ArrowDown', 'ArrowDown', 'Enter']) { await p.keyboard.press(k); await frame(p); } }],
  ['drag the slider', async (p) => { await drag(p, ...await by(p.getByRole('slider', { name: 'Fewest sessions' }), 30)); await p.mouse.up(); }],
  ['side by side instead of stacked', async (p) => { await p.getByRole('switch').click(); }],
  ['point at the question mark', async (p) => { await p.getByRole('button', { name: 'About' }).hover(); await p.getByRole('tooltip').first().waitFor({ state: 'attached' }); }],
  ['make a column wider', async (p) => { await p.mouse.move(5, 5); await drag(p, ...await by(sizer(p, 'Page'), 120)); await p.mouse.up(); }],
  ['drag a column, not yet dropped', async (p) => { await drag(p, ...await by(header(p, 'Users'), -260)); }],
  ['drop it', async (p) => { await p.mouse.up(); await p.waitForTimeout(400); }],
  ['hide two columns', async (p) => { await button(p, 'Columns ▾').click(); for (const c of ['Views', 'Source']) await p.getByRole('menuitemcheckbox', { name: c }).click(); }],
  ['close the menu', async (p) => { await p.keyboard.press('Escape'); await p.waitForTimeout(50); }],
  ['scroll down and sideways', async (p) => { await sheet(p).evaluate((e) => { e.scrollTo(180, 1500); }); }],
  ['open a row', async (p) => { await sheet(p).getByRole('row').nth(5).getByRole('cell').nth(1).dblclick(); await p.getByRole('dialog').waitFor(); }],
  ['its facts', async (p) => { await p.getByRole('tab', { name: 'Facts' }).click(); }],
  ['close it', async (p) => { await button(p, 'Close').click(); }],
  ['dark', async (p) => { await button(p, 'Dark').click(); }],
  ['a smaller window', async (p) => { await p.setViewportSize({ width: 1000, height: 1000 }); }],
  ['as printed', async (p) => { await p.setViewportSize({ width: 1440, height: 1000 }); await p.emulateMedia({ media: 'print' }); }],
  ['on the screen again', async (p) => { await p.emulateMedia({ media: 'screen' }); }],
  ['live for 5 seconds', async (p) => { await button(p, 'Realtime').click(); for (let i = 1; i <= 5; i++) { await button(p, 'Next second').click(); await p.getByText(`Second ${i}`, { exact: true }).waitFor(); await p.waitForTimeout(200); } }],
];
const STEPS = { main: MAIN, analysis: ANALYSIS }[o.steps];
if (!STEPS) throw new Error(`--steps is main or analysis, not ${o.steps}`);

const look = () => {
  const boxes = [];
  for (const e of document.querySelectorAll('body *')) {
    const b = e.getBoundingClientRect();
    if (e.tagName === 'SCRIPT' || e.tagName === 'STYLE') continue;
    boxes.push([e.tagName.toLowerCase() + (typeof e.className === 'string' && e.className ? `.${e.className.split(' ')[0]}` : ''), b.x, b.y, b.width, b.height]);
  }
  return { boxes, text: [...document.querySelectorAll('[role=row]')].map((r) => r.textContent) };
};

const round = (n, d = 1) => Math.round(n * 10 ** d) / 10 ** d;
async function drive(name, exe) {
  const dir = path.join(o.out, name), profile = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-dash-'));
  fs.rmSync(dir, { recursive: true, force: true });
  fs.mkdirSync(dir, { recursive: true });
  const args = name === 'chromium' ? chromiumFlags(profile).filter((f) => !/user-data-dir|host-resolver|remote-debugging/.test(f)) : [];
  // As tests start it. Through `launchServer` a second Playwright passes each message on, which adds 9 ms to a picture.
  const browser = await chromium.launch({ executablePath: exe, args });
  const pid = Number(spawnSync('pgrep', ['-P', String(process.pid)], { encoding: 'utf8' }).stdout.trim().split('\n').at(-1)), usage = () => JSON.parse(spawnSync(tool('treemem'), [String(pid)]).stdout);
  const rows = [], errors = [];
  try {
    const page = await (await browser.newContext({ viewport: { width: 1440, height: 1000 } })).newPage();
    page.setDefaultTimeout(8000);
    // AG Grid has scroll bars of its own on a Mac, so that Linux draws the same.
    await page.addInitScript(() => Object.defineProperty(Navigator.prototype, 'platform', { get: () => 'MacIntel', configurable: true }));
    page.on('pageerror', (e) => errors.push(String(e.stack ?? e).slice(0, 400)));
    for (const [title, act] of STEPS) {
      const n = String(rows.length + 1).padStart(2, '0'), before = usage(), t0 = performance.now(), row = { title };
      rows.push(row);
      try { await act(page); await settled(page); } catch (e) { row.error = e.message.split('\n')[0]; }
      row.act = round(performance.now() - t0);
      const t1 = performance.now();
      try {
        const png = await page.screenshot();
        row.shot = round(performance.now() - t1);
        const after = usage();
        Object.assign(row, { cpu: round(after.cpuMs - before.cpuMs), mb: round(after.bytes / 1048576), privateMb: round(after.privateBytes / 1048576) });
        fs.writeFileSync(path.join(dir, `${n}.png`), png);
        fs.writeFileSync(path.join(dir, `${n}.json`), JSON.stringify(await page.evaluate(look)));
      } catch (e) { row.error ??= e.message.split('\n')[0]; }
      if (o.only && rows.length >= Number(o.only)) break;
    }
    const soak = [];
    for (let i = 0; i < Number(o.soak); i++) {
      if (i % 10 === 0) soak.push(round(usage().bytes / 1048576));
      for (const view of ['Realtime', 'Overview']) { await button(page, view).click(); await settled(page); }
      await button(page, 'google').click(); await settled(page);
      await page.getByRole('columnheader', { name: 'Views' }).click(); await wheel(page, scroller(page), 3, 900);
    }
    return { rows, errors, soak };
  } finally {
    await browser.close().catch(() => {});
    fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
  }
}

function compare(i) {
  const n = String(i + 1).padStart(2, '0'), file = (who, kind) => path.join(o.out, who, `${n}.${kind}`);
  if (!['chromium', 'nosferatab'].every((w) => fs.existsSync(file(w, 'json')))) return {};
  const [a, b] = ['chromium', 'nosferatab'].map((w) => decodePng(fs.readFileSync(file(w, 'png'))));
  let pixels = 0;
  const mask = Buffer.alloc(a.data.length, 255);
  for (let k = 0; k < a.data.length; k += 4) {
    const d = Math.max(Math.abs(a.data[k] - b.data[k]), Math.abs(a.data[k + 1] - b.data[k + 1]), Math.abs(a.data[k + 2] - b.data[k + 2]));
    if (d > 2) { pixels++; mask[k + 1] = mask[k + 2] = 0; }
  }
  fs.writeFileSync(path.join(o.out, `diff-${n}.png`), encodePng({ width: a.width, height: a.height, data: mask }));
  const [x, y] = ['chromium', 'nosferatab'].map((w) => JSON.parse(fs.readFileSync(file(w, 'json'))));
  let boxes = 0, first;
  for (let k = 0; k < Math.max(x.boxes.length, y.boxes.length); k++) {
    const p = x.boxes[k], q = y.boxes[k];
    if (p && q && p[0] === q[0] && [1, 2, 3, 4].every((j) => Math.abs(p[j] - q[j]) <= 1 / 64)) continue;
    boxes++;
    first ??= `${JSON.stringify(p)} -> ${JSON.stringify(q)}`;
  }
  const texts = x.text.filter((t, k) => t !== y.text[k]).length + Math.max(0, y.text.length - x.text.length);
  return { pixels, boxes, of: x.boxes.length, first, texts };
}

const found = {};
if (!o['no-chrome']) found.chromium = await drive('chromium', await fetchChromium('chrome-headless-shell'));
if (o.browser) found.nosferatab = await drive('nosferatab', path.resolve(o.browser));
const cell = (r, k) => (r?.[k] === undefined ? '-' : r[k]);
const lines = ['| Step | Act ms, Chromium / ours | Picture ms | CPU ms | Memory MB | Pixels | Boxes | Rows of text |', '|---|---|---|---|---|---|---|---|'];
STEPS.forEach(([title], i) => {
  const c = found.chromium?.rows[i], n = found.nosferatab?.rows[i];
  if (!c && !n) return;
  const same = compare(i);
  lines.push(`| ${title} | ${['act', 'shot', 'cpu', 'mb'].map((k) => `${cell(c, k)} / ${cell(n, k)}`).join(' | ')} | ${same.pixels ?? '-'} | ${same.boxes ?? '-'} of ${same.of ?? '-'} | ${same.texts ?? '-'} |`);
  if (n) Object.assign(n, same);
  for (const [who, r] of [['Chromium', c], ['nosferatab', n]]) if (r?.error) lines.push(`| ${who}: ${r.error.slice(0, 160)} |`);
});
for (const [who, f] of Object.entries(found)) {
  if (f.errors.length) lines.push('', `${who}, page errors (${f.errors.length}): ${f.errors[0]}`);
  if (f.soak.length) lines.push('', `${who}, memory in MB every 10 rounds: ${f.soak.join(', ')}`);
}
console.log(lines.join('\n'));
fs.writeFileSync(path.join(o.out, 'report.json'), JSON.stringify(found, null, 1));
site.stop();
