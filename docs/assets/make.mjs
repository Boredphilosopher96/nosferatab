// Makes the pictures of the README with Nosferatab itself: benchmark-*.png, compare.png and demo.gif.
//   node docs/assets/make.mjs [--browser out/nosferatab] [--only charts,compare,demo]
// The last two need `npm ci --prefix examples/app`. compare fetches the pinned Chromium, demo needs ffmpeg.
//
// The look follows the Blood language and the projects around it: near-black, one red, OpenMono for text, Anton for the name,
// and red stamps behind the words that matter. nosferatab.svg and logo.svg are drawings of their own.
import { execFileSync, spawn } from 'node:child_process';
import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { fetchChromium } from '../../harness/runner/lib/chromium.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, '../..');
const APP = path.join(ROOT, 'examples/app');
const { values: o } = parseArgs({ options: { browser: { type: 'string', default: path.join(ROOT, 'out/nosferatab') }, only: { type: 'string', default: 'charts,compare,demo' } } });
const browser = path.resolve(o.browser);
const only = o.only.split(',');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'nosferatab-pictures-'));

const DARK = { ground: '#0a0a0a', surface: '#131211', ink: '#f4f2ee', body: '#c9c6c0', quiet: '#8a857f', rule: '#343230', bar: '#4a4a4a', red: '#dc1f3a' };
const LIGHT = { ground: '#ffffff', surface: '#ffffff', ink: '#0a0a0a', body: '#333333', quiet: '#666666', rule: '#d0d0d0', bar: '#b0b0b0', red: '#dc1f3a' };

const font = (name) => pathToFileURL(path.join(work, name)).href;
const base = (c) => `
  @font-face { font-family: OpenMono; src: url(${font('openmono-regular.woff2')}) }
  @font-face { font-family: OpenMono; src: url(${font('openmono-bold.woff2')}); font-weight: 700 }
  * { box-sizing: border-box; margin: 0 }
  body { background: ${c.ground}; color: ${c.body}; font: 15px/22px OpenMono, monospace }
  mark { background: ${c.red}; color: #0a0a0a; font-weight: 700; text-transform: uppercase; letter-spacing: .04em; padding: 1px 7px; border-radius: 2px }
  mark.other { background: ${c.bar}; color: ${c.ink} }`;

const run = (...args) => {
  try {
    return execFileSync(browser, args, { cwd: work, env: { ...process.env, PWD: work }, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
  } catch (error) {
    if (args[0] === 'compare' && error.stdout) return error.stdout; // its exit code says that something differs
    throw error;
  }
};

let pages = 0;
function picture(html, width, height, dpr, to) {
  const name = `page-${++pages}`;
  fs.writeFileSync(path.join(work, `${name}.html`), `<!doctype html><meta charset="utf-8">${html}`);
  run('capture', `${name}.html`, '--out', name, '--viewport', `${width}x${height}`, '--dpr', String(dpr));
  fs.copyFileSync(path.join(work, name, 'screenshot.png'), to);
}

// The figures of docs/performance.md, "Figures in the README". Change both together.
// name, where, Chromium, Nosferatab, unit
const FIGURES = [
  ['Time', [
    ['CI suite, all tests pass', 'M1 Max', 6.37, 3.18, 's'],
    ['CI suite, two tests fail', 'M1 Max', 8.12, 4.73, 's'],
    ['Export a chart as a picture', 'M1 Max', 1.27, 0.83, 's'],
    ["34 of Grafana's own tests", 'M1 Max', 42.9, 33.8, 's'],
    ["Superset's own 126 tests", 'Linux', 423, 379, 's'],
  ]],
  ['Peak memory', [
    ['Developing with Vite', 'M1 Max', 196, 82, 'MB'],
    ["34 of Grafana's own tests", 'M1 Max', 2033, 906, 'MB'],
    ["Superset's own 126 tests", 'Linux', 1411, 976, 'MB'],
  ]],
];

function charts() {
  const say = (n) => n.toLocaleString('en-US');
  const FULL = 420;
  for (const [name, c] of [['dark', DARK], ['light', LIGHT]]) {
    const rows = FIGURES.map(([group, list]) => `<h2>${group}</h2>${list.map(([task, where, theirs, ours, unit]) => `
      <div class="row"><p>${task}<br><span>${where}</span></p>
        <div><div class="bar"><i class="ours" style="width:${(FULL * ours) / theirs}px"></i><b>${say(ours)} ${unit}</b></div>
          <div class="bar"><i style="width:${FULL}px"></i><span>${say(theirs)} ${unit}</span></div></div>
        <mark>${Math.round((ours / theirs) * 100)}%</mark></div>`).join('')}`).join('');
    picture(`<style>${base(c)}
      body { padding: 28px 32px }
      header { display: flex; gap: 22px; align-items: center }
      h2 { font: 700 15px/22px OpenMono; color: ${c.ink}; margin: 22px 0 6px; padding-top: 14px; border-top: 1px solid ${c.rule} }
      .row { display: grid; grid-template-columns: 290px 1fr auto; align-items: center; height: 54px }
      p { color: ${c.ink}; line-height: 19px } span { color: ${c.quiet} } p span { font-size: 13px }
      .bar { display: flex; align-items: center; gap: 12px; height: 18px } b { color: ${c.ink} }
      i { height: 14px; background: ${c.bar} } i.ours { background: ${c.red} }</style>
      <header><mark>Nosferatab</mark><mark class="other">Chromium 161</mark><span>less is better</span></header>${rows}`, 960, 628, 2, path.join(HERE, `benchmark-${name}.png`));
  }
}

function freePort() {
  return new Promise((done) => {
    const s = net.createServer().listen(0, () => {
      const { port } = s.address();
      s.close(() => done(port));
    });
  });
}

async function compare(url) {
  run('compare', url, '--reference', 'chromium', '--chromium', await fetchChromium('chrome-headless-shell'), '--out', 'both', '--viewport', '960x660', '--dpr', '2');
  // Only Chromium's picture is taken from there. `run` waits for the font that the page loads by itself, compare doesn't yet.
  const steps = [{ tool: 'open', args: { url, width: 960, height: 660, dpr: 2 } }, { tool: 'diff', args: { baseline: 'both/chromium.png', save: 'both/nosferatab.png' } }];
  fs.writeFileSync(path.join(work, 'compare.json'), JSON.stringify({ steps }));
  console.log(`compare.png: ${JSON.parse(run('run', '--json', 'compare.json')).steps[1].answer.split('\n')[0]}. The README says so, too.`);
  picture(`<style>${base(DARK)} body { display: flex; gap: 20px; padding: 20px } figure { flex: 1 } figcaption { margin-bottom: 12px } img { width: 100%; display: block; border: 1px solid ${DARK.rule} }</style>
    <figure><figcaption><mark class="other">Chromium 161</mark></figcaption><img src="both/chromium.png"></figure>
    <figure><figcaption><mark>Nosferatab</mark></figcaption><img src="both/nosferatab.png"></figure>`, 1280, 502, 2, path.join(HERE, 'compare.png'));
}

function demo(url) {
  const VIEW = { width: 960, height: 660, dpr: 2 };
  const shot = (name) => ({ tool: 'screenshot', args: { path: `${name}.png` } });
  const steps = [
    { tool: 'open', args: { url, ...VIEW } }, shot('open'),
    { tool: 'act', args: { steps: [{ do: 'click', target: 'text=Visits' }] } }, shot('sort'),
    { tool: 'act', args: { steps: [{ do: 'fill', target: 'input[type=search]', text: 'docs' }] } }, shot('filter'),
    { tool: 'act', args: { steps: [{ do: 'hover', target: '.u-over' }] } }, shot('hover'),
    { tool: 'open', args: { url, ...VIEW } }, shot('before'),
    { tool: 'open', args: { url: `${url}?v=2`, ...VIEW } }, shot('after'),
    { tool: 'diff', args: { baseline: 'before.png' } },
    { tool: 'evaluate', args: { source: '(({ x, y, width, height }) => [x, y, width, height])(document.querySelector(".export").getBoundingClientRect())' } },
  ];
  fs.writeFileSync(path.join(work, 'demo.json'), JSON.stringify({ steps }));
  const answers = JSON.parse(run('run', '--json', 'demo.json')).steps.map((s) => s.answer);
  // Lines of an answer, picked by what they hold. A line that isn't there any more stops the script.
  const pick = (answer, ...parts) => parts.map((part) => {
    const line = answer.split('\n').find((l) => l.includes(part));
    if (!line) throw new Error(`no line with ${part} in:\n${answer}`);
    return line.length > 47 ? `${line.slice(0, 45).trimEnd()} …` : line;
  }).join('\n').replace(/^( *)/, '').replaceAll('&', '&amp;').replaceAll('<', '&lt;');
  const flat = (text) => text.replace(/^ {2}/gm, '');
  const scenes = [
    ['open', 'localhost:5173', flat(pick(answers[0], 'heading "Traffic"', 'canvas', 'drawn at y=', 'searchbox', '10,000 pages', 'button "Export"', 'table "Pages"')), 'open', 2.4],
    ['act', 'click "Visits"', pick(answers[2], '49,990', '49,984'), 'sort', 2],
    ['act', 'fill "Filter pages" with "docs"', pick(answers[4], '2,019 pages', '49,963'), 'filter', 2],
    ['act', 'hover the chart', pick(answers[6], 'tooltip'), 'hover', 2],
    ['diff', 'baseline before.png', flat(pick(answers[12].replace(/, (?=src)/g, '\n    ').replace(' .export', ''), 'button.export', 'padding-top', 'src/toolbar-v2.css', 'size ')).replace(/src\S+/, '<b>$&</b>'), 'after', 5],
  ];
  const [x, y, w, h] = JSON.parse(answers[13].match(/\[[^\]]*\]/)[0]);
  const scale = 708 / 960;
  const list = [];
  const frame = (done, typed, seconds) => {
    const told = scenes.slice(0, done).map(([tool, what, answer], i) => `<p><mark>${tool}</mark> ${what}</p><pre class="${typed === undefined && i === done - 1 ? 'new' : ''}">${answer}</pre>`).join('');
    const name = done ? scenes[done - 1][3] : null;
    const found = name === 'after' ? `<div class="found" style="left:${x * scale - 9}px;top:${y * scale - 9}px;width:${w * scale + 18}px;height:${h * scale + 18}px"></div>` : '';
    const file = `frame-${String(list.length).padStart(2, '0')}.png`;
    picture(`<style>${base(DARK)} body { width: 1280px; height: 600px; padding: 20px; display: flex; gap: 20px; font-size: 14px }
      .said { width: 510px; height: 560px; border: 1px solid ${DARK.rule}; padding: 18px 20px; display: flex; flex-direction: column; justify-content: flex-end; overflow: hidden }
      p { color: ${DARK.ink}; margin-top: 13px; white-space: pre } pre { font: 14px/21px OpenMono; color: ${DARK.quiet}; margin-top: 4px } pre.new { color: ${DARK.body} } b { color: ${DARK.ink} }
      .page { width: 710px; height: 560px; border: 1px solid ${DARK.rule}; overflow: hidden } .bar { height: 38px; padding: 8px 14px; background: ${DARK.surface}; border-bottom: 1px solid ${DARK.rule}; color: ${DARK.quiet} }
      .view { position: relative } img { width: 708px; display: block } .found { position: absolute; border: 3px solid ${DARK.ink} }</style>
      <div class="said">${told}${typed === undefined ? '' : `<p><mark>${scenes[done][0]}</mark> ${typed}<span style="color:${DARK.red}">█</span></p>`}</div>
      <div class="page"><div class="bar">${name ? `localhost:5173${name === 'after' ? '/?v=2' : ''}` : ''}</div>${name ? `<div class="view"><img src="${name}.png">${found}</div>` : ''}</div>`, 1280, 600, 1.25, path.join(work, file));
    list.push(`file '${file}'\nduration ${seconds}`);
  };
  scenes.forEach(([, what, , , seconds], i) => {
    for (const part of [0, 0.5, 1]) frame(i, what.slice(0, Math.ceil(what.length * part)), part === 1 ? 0.4 : 0.2);
    frame(i + 1, undefined, seconds);
  });
  list.push(list.at(-1).split('\n')[0]);
  fs.writeFileSync(path.join(work, 'frames.txt'), list.join('\n'));
  execFileSync('ffmpeg', ['-y', '-loglevel', 'error', '-f', 'concat', '-safe', '0', '-i', 'frames.txt', '-vf',
    'fps=10,split[a][b];[a]palettegen=max_colors=128[p];[b][p]paletteuse=dither=none:diff_mode=rectangle', path.join(HERE, 'demo.gif')], { cwd: work });
}

let server;
try {
  for (const f of ['openmono-regular.woff2', 'openmono-bold.woff2']) fs.copyFileSync(path.join(APP, 'src/fonts', f), path.join(work, f));
  if (only.includes('charts')) charts();
  if (only.includes('compare') || only.includes('demo')) {
    const port = await freePort();
    const vite = path.join(APP, 'node_modules/vite/bin/vite.js');
    server = spawn(process.execPath, [vite, '--port', String(port), '--strictPort', '--host', '127.0.0.1'], { cwd: APP, stdio: 'ignore' });
    const url = `http://127.0.0.1:${port}/`;
    for (let i = 0; !(await fetch(url).then((r) => r.ok, () => false)); i++) {
      if (i > 200) throw new Error('the example app did not start');
      await new Promise((r) => setTimeout(r, 50));
    }
    if (only.includes('compare')) await compare(url);
    if (only.includes('demo')) demo(url);
  }
} finally {
  server?.kill();
  fs.rmSync(work, { recursive: true, force: true });
}
