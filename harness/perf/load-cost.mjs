#!/usr/bin/env node
// Counts the instructions that loading a small shop page takes, over CDP as a test tool does it. They repeat
// within 1%, even on shared machines where times don't. Linux only, needs valgrind.
//   load-cost.mjs BIN [--limit MILLIONS]
// The page has a style sheet, images that its styles don't mention, and a script that builds the page from
// two JSON answers, so it stands for what most apps do before a test can begin. Work that slips into every
// page shows here at once: 28 of 61 million instructions were such work once, and no test had noticed.
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { spawn, spawnSync } from 'node:child_process';
import { parseArgs } from 'node:util';
import { Page } from './browsers.mjs';

// Scripts kept from an earlier run would make the counts differ.
process.env.NOSFERATAB_COMPILED = '0';

const { values: o, positionals: [bin] } = parseArgs({ allowPositionals: true, options: { limit: { type: 'string' } } });
if (!bin) { console.error('usage: load-cost.mjs BIN [--limit MILLIONS]'); process.exit(2); }

const css = Array.from({ length: 60 }, (_, i) => `.c${i}, .box .c${i}:hover { color: rgb(${i}, 0, 0); padding: ${i % 7}px; margin: 0 auto; border: 1px solid #ccc }`).join('\n')
  + '\n.card { display: flex; gap: 8px } @media (max-width: 600px) { .card { display: block } }';
const js = `const money = n => new Intl.NumberFormat('en-US', { style: 'currency', currency: 'USD' }).format(n);
let left = 2, say;
const built = new Promise((done) => { say = () => { if (!--left) done('built'); }; });
const add = (to, tag, text, name) => { const e = document.createElement(tag); if (name) e.className = name; e.textContent = text; to.appendChild(e); return e; };
document.addEventListener('DOMContentLoaded', () => {
  document.querySelector('#menu').addEventListener('click', e => e.target.classList.toggle('open'));
  fetch('product.json').then(r => r.json()).then(p => {
    document.querySelector('#name').textContent = p.name;
    document.querySelector('#price').textContent = money(p.price);
    const list = document.querySelector('#facts');
    for (const f of p.facts) add(list, 'li', f, 'c' + f.length);
    say();
  });
  const x = new XMLHttpRequest();
  x.open('GET', 'reviews.json');
  x.onload = () => { for (const r of JSON.parse(x.responseText)) { const card = add(document.querySelector('#reviews'), 'div', '', 'card'); add(card, 'h4', r.who); add(card, 'p', r.text); } say(); };
  x.send();
});`;
const gif = Buffer.from('R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7', 'base64');
const files = {
  '/': ['text/html', `<!doctype html><html><head><title>Shop</title><link rel=stylesheet href=shop.css><script src=shop.js></script></head><body>
<nav><button id=menu>Menu</button>${Array.from({ length: 12 }, (_, i) => `<a class="c${i}" href="/p/${i}">Part ${i}</a>`).join('')}</nav>
<main class=box><img src=a.gif><h1 id=name></h1><p id=price></p><ul id=facts></ul><section id=reviews></section>
${Array.from({ length: 30 }, (_, i) => `<div class="card c${i}"><img src="${i % 3}.gif"><p>Thing ${i} is <b>good</b></p></div>`).join('\n')}</main></body></html>`],
  '/shop.css': ['text/css', css],
  '/shop.js': ['text/javascript', js],
  '/product.json': ['application/json', JSON.stringify({ name: 'Lamp', price: 24.5, facts: Array.from({ length: 12 }, (_, i) => 'fact '.repeat(i % 4 + 1)) })],
  '/reviews.json': ['application/json', JSON.stringify(Array.from({ length: 10 }, (_, i) => ({ who: `Person ${i}`, text: 'Works as it should. '.repeat(3) })))],
};
const server = http.createServer((q, r) => {
  const [type, body] = files[q.url] ?? (q.url.endsWith('.gif') ? ['image/gif', gif] : []);
  r.writeHead(type ? 200 : 404, { 'content-type': type ?? 'text/plain' });
  r.end(body);
});
await new Promise((done) => server.listen(0, '127.0.0.1', done));
const url = `http://127.0.0.1:${server.address().port}/`;

async function count(loads) {
  const child = spawn('valgrind', ['--tool=cachegrind', '--cache-sim=no', '--fair-sched=yes', '--smc-check=all-non-file', '--cachegrind-out-file=/dev/null', path.resolve(bin), 'serve', '--port', '0'],
    { stdio: ['ignore', 'inherit', 'pipe'] });
  let log = '';
  const ended = new Promise((done) => child.on('exit', done));
  const ws = await new Promise((done, fail) => {
    child.stderr.on('data', (d) => { log += d; const m = /listening on (ws:\S+)/.exec(log); if (m) done(m[1]); });
    ended.then(() => fail(new Error(log)));
  });
  const page = await Page.open({ ws });
  for (let i = 0; i < loads; i++) {
    await page.create();
    await page.goto(url);
    // Asking again and again would count the questions, and how many there are depends on the machine.
    await page.until("typeof built === 'object'");
    if (await page.eval('built', true) !== 'built') throw new Error('the page was not built');
    await page.destroy();
  }
  page.send('Browser.close', {}, null).catch(() => {});
  await ended;
  const n = /I\s+refs:\s+([\d,]+)/.exec(log);
  if (!n) throw new Error(log);
  return Number(n[1].replaceAll(',', ''));
}

if (spawnSync('valgrind', ['--version']).status !== 0) { console.error('needs valgrind'); process.exit(2); }
const [few, many] = [5, 25];
const each = (await count(many) - await count(few)) / (many - few) / 1e6;
const limit = o.limit === undefined ? Infinity : Number(o.limit);
const text = `One load of the shop page takes ${each.toFixed(1)} million instructions${o.limit === undefined ? '' : `, and may take ${limit}`}.`;
console.log(text);
if (process.env.GITHUB_STEP_SUMMARY) fs.appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${text}\n`);
if (!(each <= limit)) console.error('Something new runs on every page. Find it with callgrind, or raise the limit if the page got better for it.');
process.exit(each <= limit ? 0 : 1);
