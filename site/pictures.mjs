// Makes the pictures and the answers that the website shows, with our own browser and the example app:
//
//   node site/pictures.mjs --browser PATH       (needs `npm ci --prefix examples/app` once)
//
// It breaks the app's button, asks `diff` what changed, writes site/web/pictures, and prints what index.html quotes.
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

// One changed line of the app's own toolbar.css.
const BREAK = ['padding: 6px 16px;', 'padding: 12px 16px;'];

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
  const css = fs.readFileSync(path.join(app, 'src/toolbar.css'), 'utf8');
  const main = path.join(app, 'src/main.jsx');
  // The app loads toolbar-v2.css for ?v=2. Ours are toolbar.css with one line changed, under the same name.
  const change = ([from, to]) => {
    const at = css.lastIndexOf(from);
    if (at < 0) throw new Error(`toolbar.css has no ${from}`);
    fs.writeFileSync(path.join(app, 'src/toolbar-v2.css'), css.slice(0, at) + to + css.slice(at + from.length));
  };
  if (!fs.readFileSync(main, 'utf8').includes('toolbar-v2.css')) throw new Error('main.jsx loads no toolbar-v2.css');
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
  console.log(`The page says how many pixels differ. diff says: ${same.split('\n')[0]}`);

  change(BREAK);
  const answers = steps([
    { tool: 'open', args: { url, ...VIEW } }, { tool: 'screenshot', args: { path: 'before.png' } },
    { tool: 'open', args: { url: `${url}?v=2`, ...VIEW } }, { tool: 'screenshot', args: { path: 'change.png' } },
    { tool: 'diff', args: { baseline: 'before.png' } },
    { tool: 'evaluate', args: { source: '(({ x, y, width, height }) => [x, y, width, height])(document.querySelector(".export").getBoundingClientRect())' } },
  ]);
  fs.copyFileSync(path.join(work, 'change.png'), path.join(OUT, 'change.png'));
  const [x, y, w, h] = JSON.parse(answers[5].match(/\[[^\]]*\]/)[0]);
  const part = (n, of) => `${((n / of) * 100).toFixed(2)}%`;
  console.log(`\nThe page quotes lines of this answer of diff:\n${answers[4]}`);
  console.log(`\nThe frame around the button, .found in index.html:\nleft:${part(x, VIEW.width)};top:${part(y, VIEW.height)};width:${part(w, VIEW.width)};height:${part(h, VIEW.height)}`);
} finally {
  server?.kill();
  fs.rmSync(work, { recursive: true, force: true });
}
