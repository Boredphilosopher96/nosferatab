// First load of the dashboard in a new browser, with and without compiled scripts. Args: program, runs
import { spawnSync } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os';
import http from 'node:http'; import { spawn } from 'node:child_process';
const M = '$HOME/MyProjects/nosferatab/.mac', D = `${M}/h3/harness/perf/dashboard`;
const { chromium } = await import(`${D}/node_modules/playwright-core/index.mjs`), { start } = await import(`${D}/server.mjs`);
const [program, runs] = [path.resolve(process.argv[2]), +process.argv[3]], site = await start(), url = `${site.url}?rows=5000`;
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-first-')), home = path.join(dir, 'home');
process.on('exit', () => fs.rmSync(dir, { recursive: true, force: true }));
const base = { ...process.env, NOSFERATAB_HOME: home };
const c = await new Promise((r) => { const p = spawn(program, ['compile', '--', program, 'capture', url, '--out', path.join(dir, 'out')], { cwd: dir, env: base, stdio: ['ignore', 'inherit', 'inherit'] }); p.on('exit', r); });
console.log('compile exit', c, fs.existsSync(path.join(home, 'compiled')) ? fs.readdirSync(path.join(home, 'compiled')).map((f) => `${f} ${fs.statSync(path.join(home, 'compiled', f)).size}`) : 'no folder');
const src = fs.readFileSync(`${D}/session-local.mjs`, 'utf8');
const free = () => new Promise((r) => { const s = http.createServer().listen(0, '127.0.0.1', () => { const { port } = s.address(); s.close(() => r(port)); }); });
const t = { usual: [], compiled: [] }, again = { usual: [], compiled: [] };
for (let i = -1; i < runs; i++) for (const how of i % 2 ? ['compiled', 'usual'] : ['usual', 'compiled']) {
  const port = await free(), p = spawn(program, ['serve', '--port', String(port)], { env: how === 'compiled' ? { ...base, NOSFERATAB_COMPILED: '1' } : base, stdio: ['ignore', 'ignore', 'inherit'] });
  let b; for (let k = 0; k < 200 && !b; k++) b = await chromium.connectOverCDP(`http://127.0.0.1:${port}`).catch(() => new Promise((r) => setTimeout(r, 10)));
  const go = async () => { const page = await (await b.newContext()).newPage(), a = performance.now(); await page.goto(url); await page.getByRole('table', { name: 'Pages' }).waitFor(); await page.evaluate(() => document.body.offsetHeight); return performance.now() - a; };
  const first = await go(), second = await go(); if (i >= 0) { t[how].push(first); again[how].push(second); }
  await b.close(); p.kill(); await new Promise((r) => p.on('exit', r));
}
const say = (v) => { v = [...v].sort((a, b) => a - b); return `${v[v.length >> 1].toFixed(0)} (${v[0].toFixed(0)}–${v.at(-1).toFixed(0)})`; };
for (const how of ['usual', 'compiled']) console.log(`${how}: first load ${say(t[how])} ms, second ${say(again[how])} ms`);
site.stop(); process.exit(0);
