#!/usr/bin/env node
// What recording the dashboard costs: the same steps over MCP, with and without a recording. See README.md.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn, spawnSync } from 'node:child_process';
import { createInterface } from 'node:readline';
import { parseArgs } from 'node:util';
import { fileURLToPath } from 'node:url';
import { tool } from '../browsers.mjs';

const { values: o } = parseArgs({ options: {
  browser: { type: 'string' }, rows: { type: 'string', default: '20000' }, runs: { type: 'string', default: '3' },
  dpr: { type: 'string', default: '1' }, pause: { type: 'string', default: '0' }, keep: { type: 'string' },
} });
if (!o.browser) throw new Error('give the program with --browser PATH');
const here = path.dirname(fileURLToPath(import.meta.url));
if (!fs.existsSync(path.join(here, 'node_modules'))) spawnSync('npm', ['ci', '--no-audit', '--no-fund'], { cwd: here, stdio: 'inherit' });
await import('./build.mjs');
const { start } = await import('./server.mjs');
const site = await start();
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-film-'));

const pause = Number(o.pause);
const js = (source) => ['evaluate', { source }];
const press = (name) => js(`[...document.querySelectorAll('button, [role=columnheader]')].find((e) => e.textContent.trim() === '${name}').click()`);
const times = (n, f) => Array.from({ length: n }, (_, i) => f(i));
// The app says itself when it has caught up. Then two frames, so that charts and observers have run.
const ready = js("while (document.querySelector('output')?.textContent !== 'ready') await new Promise((r) => { setTimeout(r, 10); }); for (let i = 0; i < 2; i++) await new Promise(requestAnimationFrame)");
const STEPS = [
  ['load', [['open', { url: `${site.url}?rows=${o.rows}` }]]],
  ['move along a chart, 20 points', times(20, (i) => js(`{ const c = document.querySelector('[aria-label="Traffic by day"] canvas'), b = c.getBoundingClientRect(); c.dispatchEvent(new MouseEvent('mousemove', { bubbles: true, clientX: b.x + b.width * ${0.2 + i * 0.03}, clientY: b.y + b.height / 2 })); await new Promise(requestAnimationFrame) }`))],
  ['filter by source', [press('google')]],
  ['back to all data', [press('google')]],
  ['sort the table', [press('Users')]],
  ['scroll the table, 20 turns', times(20, () => js(`{ const t = document.querySelector('[role=table][aria-label=Pages]'); t.scrollTop += 400; await new Promise(requestAnimationFrame) }`))],
  ['switch to dark and back', times(2, () => press('Dark'))],
  ['open live view', [press('Realtime')]],
  ['20 live updates', times(20, (i) => {
    // The numbers arrive over the network, and the app says "ready" while they are on their way.
    const [, { source }] = press('Next second');
    return js(`${source}; while (![...document.querySelectorAll('span')].some((e) => e.textContent.trim() === 'Second ${i + 1}')) await new Promise((r) => { setTimeout(r, 1); }); await new Promise(requestAnimationFrame)`);
  })],
];

async function run(recorded) {
  const child = spawn(path.resolve(o.browser), ['mcp'], { stdio: ['pipe', 'pipe', 'inherit'], cwd: dir, env: { ...process.env, PWD: dir } });
  const waiting = new Map();
  createInterface({ input: child.stdout }).on('line', (l) => { const m = JSON.parse(l); waiting.get(m.id)?.(m); });
  child.on('exit', (code) => { for (const f of waiting.values()) f({ error: { message: `stopped with ${code}` } }); });
  let id = 0;
  const send = (method, params) => new Promise((resolve, reject) => {
    waiting.set(++id, (m) => (m.error ? reject(new Error(m.error.message)) : resolve(m.result)));
    child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', id, method, params })}\n`);
  });
  const call = async (name, args) => {
    const r = await send('tools/call', { name, arguments: args });
    const text = r.content.map((c) => c.text ?? '').join(' ');
    if (r.isError) throw new Error(`${name} ${JSON.stringify(args)}: ${text}`);
    return text;
  };
  const usage = () => JSON.parse(spawnSync(tool('treemem'), [String(child.pid)]).stdout);
  const watch = spawn(tool('treemem'), ['-w', '5', String(child.pid)], { stdio: ['pipe', 'pipe', 'inherit'] });
  let peak = '';
  watch.stdout.on('data', (d) => { peak += d; });
  const watched = new Promise((r) => { watch.on('close', r); });
  try {
    await send('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'perf', version: '1' } });
    child.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n');
    // The video gets the size of the page that is open.
    await call('open', { url: 'data:text/html,', width: 1440, height: 1000, dpr: Number(o.dpr) });
    if (recorded) await call('video', { path: path.join(dir, 'a.mp4') });
    const rows = [];
    for (const [name, calls] of STEPS) {
      const cpu = usage().cpuMs;
      let ms = 0;
      for (const [t, args] of [...calls, ready]) {
        const from = performance.now();
        await call(t, args);
        ms += performance.now() - from;
        if (pause) await new Promise((r) => { setTimeout(r, pause); });
      }
      rows.push({ name, ms, cpu: usage().cpuMs - cpu });
    }
    const said = recorded ? await call('video', {}) : '';
    watch.stdin.end();
    await watched;
    return { rows, peak: JSON.parse(peak), said, bytes: recorded ? fs.statSync(path.join(dir, 'a.mp4')).size : 0 };
  } finally { watch.stdin.end(); child.kill('SIGKILL'); }
}

const middle = (list) => list.sort((a, b) => a - b)[list.length >> 1];
const runs = { plain: [], recorded: [] };
for (let i = 0; i < Number(o.runs); i++) for (const who of ['plain', 'recorded']) runs[who].push(await run(who === 'recorded'));
const pair = (f, digits = 1) => ['plain', 'recorded'].map((w) => middle(runs[w].map(f)).toFixed(digits)).join(' / ');
console.log('| Step, without / with a recording | ms | CPU ms |\n| --- | ---: | ---: |');
STEPS.forEach(([name], i) => { console.log(`| ${name} | ${pair((r) => r.rows[i].ms)} | ${pair((r) => r.rows[i].cpu, 0)} |`); });
const sum = (k) => (r) => r.rows.reduce((n, x) => n + x[k], 0);
console.log(`| all | ${pair(sum('ms'))} | ${pair(sum('cpu'), 0)} |`);
console.log(`\nPeak MB ${pair((r) => r.peak.bytes / 1e6)}, private ${pair((r) => r.peak.privateBytes / 1e6)}. ${runs.recorded[0].said.split('\n')[0]}, ${runs.recorded[0].bytes} bytes`);
if (o.keep) fs.copyFileSync(path.join(dir, 'a.mp4'), o.keep);
fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5 });
site.stop();
