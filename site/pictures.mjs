// Makes the two pictures that the website compares, with our own browser and the example app:
//
//   node site/pictures.mjs --browser PATH       (needs `npm ci --prefix examples/app` once)
//
// It writes site/web/pictures and prints how many pixels differ.
import { execFileSync, spawn } from 'node:child_process';
import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { fetchChromium } from '../harness/runner/lib/chromium.mjs';

const ROOT = path.resolve(import.meta.dirname, '..');
const OUT = path.join(ROOT, 'site/web/pictures');
const browser = path.resolve(process.argv[process.argv.indexOf('--browser') + 1]);
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'site-'));
const app = path.join(work, 'app');
const VIEW = { width: 960, height: 660, dpr: 2 };

function run(...args) {
  try {
    return execFileSync(browser, args, { cwd: work, encoding: 'utf8', env: { ...process.env, PWD: work, NOSFERATAB_HOME: path.join(work, 'home') }, maxBuffer: 1 << 26 });
  } catch (error) {
    if (args[0] === 'compare' && error.stdout) return error.stdout; // its exit code says that something differs
    throw error;
  }
}
const steps = (list) => {
  fs.writeFileSync(path.join(work, 'steps.json'), JSON.stringify({ steps: list }));
  return JSON.parse(run('run', '--json', 'steps.json')).steps.map((s) => s.answer);
};

let server;
try {
  fs.cpSync(path.join(ROOT, 'examples/app'), app, { recursive: true });
  const port = await new Promise((done) => {
    const s = net.createServer().listen(0, () => { const { port } = s.address(); s.close(() => done(port)); });
  });
  server = spawn(process.execPath, [path.join(app, 'node_modules/vite/bin/vite.js'), '--port', String(port), '--strictPort', '--host', '127.0.0.1'], { cwd: app, stdio: 'ignore' });
  const url = `http://127.0.0.1:${port}/`;
  for (let i = 0; !(await fetch(url).then((r) => r.ok, () => false)); i++) {
    if (i > 200) throw new Error('the example app did not start');
    await new Promise((r) => setTimeout(r, 50));
  }
  fs.mkdirSync(OUT, { recursive: true });

  run('compare', url, '--reference', 'chromium', '--chromium', await fetchChromium('chrome-headless-shell'), '--out', 'both', '--viewport', `${VIEW.width}x${VIEW.height}`, '--dpr', '2');
  fs.copyFileSync(path.join(work, 'both/chromium.png'), path.join(OUT, 'chromium.png'));
  const [, same] = steps([{ tool: 'open', args: { url, ...VIEW } }, { tool: 'diff', args: { baseline: 'both/chromium.png', save: 'nosferatab.png' } }]);
  fs.copyFileSync(path.join(work, 'nosferatab.png'), path.join(OUT, 'nosferatab.png'));
  console.log(same.split('\n')[0]);
} finally {
  server?.kill();
  fs.rmSync(work, { recursive: true, force: true });
}
