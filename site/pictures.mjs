// Makes the pictures and the answers that the website shows, with our own browser and the example app:
//
//   node site/pictures.mjs --browser PATH       (needs `npm ci --prefix examples/app` once)
//
// It breaks the app's button in three ways, asks `diff` what changed, and writes site/web/pictures and the
// panels in site/web/index.html. Nothing in them is written by hand.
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

// Each is one changed line of the app's own toolbar.css, and how the page describes the picture.
const BREAKS = [
  ['padding: 6px 16px;', 'padding: 12px 16px;', "The analytics page after the Export button's vertical padding went from 6px to 12px, making it taller."],
  ['background: #dc1f3a;', 'background: #343230;', "The analytics page after the Export button's background went from red to dark gray."],
  ['margin-left: auto;', 'margin-left: 0;', 'The analytics page after the Export button moved from the right end of the toolbar to the left.'],
];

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
const html = (text) => text.replaceAll('&', '&amp;').replaceAll('<', '&lt;');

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

  const panels = [];
  for (const [i, pair] of BREAKS.entries()) {
    change(pair);
    const file = `change-${i + 1}.png`;
    const answers = steps([
      { tool: 'open', args: { url, ...VIEW } }, { tool: 'screenshot', args: { path: 'before.png' } },
      { tool: 'open', args: { url: `${url}?v=2`, ...VIEW } }, { tool: 'screenshot', args: { path: file } },
      { tool: 'diff', args: { baseline: 'before.png' } },
      { tool: 'evaluate', args: { source: '(({ x, y, width, height }) => [x, y, width, height])(document.querySelector(".export").getBoundingClientRect())' } },
    ]);
    fs.copyFileSync(path.join(work, file), path.join(OUT, file));
    console.log(`\n${pair[0]}  ->  ${pair[1]}\n${answers[4]}`);
    const [x, y, w, h] = JSON.parse(answers[5].match(/\[[^\]]*\]/)[0]);
    const part = (n, of) => `${((n / of) * 100).toFixed(2)}%`;
    const text = html(answers[4].trim()).replace(/src\/[\w.-]+:?\d*(?: line \d+)?/g, '<mark>$&</mark>');
    panels.push(`<div class="panel change"><figure><div class="shot"><img src="pictures/${file}" width="1920" height="1320" loading="lazy" alt="${pair[2]}"><span class="found" style="left:${part(x, VIEW.width)};top:${part(y, VIEW.height)};width:${part(w, VIEW.width)};height:${part(h, VIEW.height)}"></span></div></figure><pre>${text}</pre></div>`);
  }
  const page = path.join(ROOT, 'site/web/index.html');
  fs.writeFileSync(page, fs.readFileSync(page, 'utf8').replace(/(<div class="panels" id="change">)[\s\S]*?(\n? *<\/div>\n  <\/div>\n<\/section>)/, (_, a) => `${a}\n${panels.join('\n')}\n    </div>\n  </div>\n</section>`));
} finally {
  server?.kill();
  fs.rmSync(work, { recursive: true, force: true });
}
