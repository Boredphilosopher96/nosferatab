#!/usr/bin/env node
// Counts the instructions of what an agent does, which repeat even on shared machines where times don't.
// Linux only, needs valgrind. See "Cost on shared machines" in README.md.
//   cost.mjs --browser PROGRAM [--update]            against expected-cost.json
//   cost.mjs --base OLD --head NEW [--max-growth PERCENT]
// Both take [--only capture,page,react], [--runs N] and [--raw], which prints every count.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn, spawnSync } from 'node:child_process';
import { parseArgs } from 'node:util';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { Page, Server } from './browsers.mjs';
import '../runner/lib/paths.mjs';

// Scripts kept from an earlier run would make the counts differ.
process.env.NOSFERATAB_COMPILED = '0';

const usage = (why) => { console.error(`${why}\nusage: cost.mjs --browser PROGRAM [--update] | --base OLD --head NEW [--max-growth PERCENT]\n       [--only capture,page,react] [--runs N] [--raw]`); process.exit(2); };
let o;
try {
  ({ values: o } = parseArgs({ options: {
    browser: { type: 'string' }, update: { type: 'boolean', default: false }, base: { type: 'string' }, head: { type: 'string' },
    'max-growth': { type: 'string' }, only: { type: 'string', default: 'capture,page,react' }, runs: { type: 'string' }, raw: { type: 'boolean', default: false },
  } }));
} catch (e) { usage(e.message); }
const GROUPS = ['capture', 'page', 'react'], groups = o.only.split(','), runs = Number(o.runs ?? (o.update ? 7 : 3)), HERE = path.dirname(fileURLToPath(import.meta.url));
if (o.browser ? o.base || o.head || o['max-growth'] : !o.base || !o.head || o.update) usage('give either --browser, or --base and --head');
if (!Number.isInteger(runs) || runs < 1) usage('--runs needs a whole number');
if (groups.some((g) => !GROUPS.includes(g))) usage(`--only knows ${GROUPS.join(', ')}`);
const most = o['max-growth'] === undefined ? Infinity : Number(o['max-growth']);
if (Number.isNaN(most)) usage('--max-growth needs a number');
if (process.platform !== 'linux' || spawnSync('valgrind', ['--version']).error) usage('counting needs Linux and valgrind (apt-get install valgrind)');
if (!globalThis.WebSocket) usage('this needs Node 22, or node --experimental-websocket before that');
const programs = (o.browser ? [o.browser] : [o.base, o.head]).map((p) => path.resolve(p));
for (const p of programs) if (!fs.existsSync(p)) usage(`there is no program ${p}`);

// How much more a case may cost, in percent. More for a page with much script, since V8 collects garbage and
// compiles on threads of its own when it sees fit, and for many short commands, whose threads wake each other
// more or less often.
const LIMIT = 3, LIMIT_WIDE = 6;
// Changes below this many millions never count. Opening a page takes only half a million, and single runs of one
// program lie 0.04 apart.
const LEAST = 0.045;
const limits = new Map();
// Cases that count as their lowest run, not the median: V8 only ever adds a collection, and does so in every third run.
// The 5,000 rows take 388 or 399 million with the same program. About 10 million of work that the program puts off fall
// into one step or another: opening a page takes 0.50 or 9.8, the 100 scripts 19.3 or 29.3. Reading the tree takes 68 or 109.
const lowest = new Set(['open a page', 'evaluate, 100 times', 'read the tree', 'build 5,000 rows', 'hover a React chart, 5 points', 'scroll a React table, 5 turns']);
const EXPECTED = path.join(HERE, 'expected-cost.json');

const rows = (n) => `<!doctype html><title>Rows</title><style>
${Array.from({ length: 100 }, (_, i) => `.c${i} { color: rgb(${i}, 0, 0); padding: ${i % 7}px; border: 1px solid #ccc }`).join('\n')}
</style><body>${Array.from({ length: n / 4 }, (_, i) => `<div class="c${i % 100} row"><p>Item ${i} <b>bold</b> and <i>text</i></p></div>`).join('\n')}`;
const nested = (depth) => `<!doctype html><title>Nested</title><style>div { padding: 1px; border-left: 1px solid #aaa }</style><body>${
  Array.from({ length: 20 }, () => `${'<div>'.repeat(depth)}deep${'</div>'.repeat(depth)}`).join('')}`;
const PAGES = { blank: '<!doctype html><title>Blank</title><body>', 'rows-1000': rows(1000), 'rows-20000': rows(20000), 'nested-50': nested(50) };
// The system's fonts differ between machines, and so does the work of finding one.
const font = fs.readFileSync(path.join(HERE, '../fixtures/assets/fonts/inter-400.woff2'));
const FONT = '<style>@font-face { font-family: Inter; src: url(inter.woff2) } body { font-family: Inter }</style>';
const SHOP = pathToFileURL(path.join(HERE, '../fixtures/13-pages/shop.html')).href;

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-cost-'));
const sleep = (ms) => new Promise((r) => { setTimeout(r, ms); });

// The processors we may use, one for each program that runs at the same time. On a single one, the threads of a
// program take turns in the same way each time, and the count doesn't depend on how many the machine has.
const processors = fs.readFileSync('/proc/self/status', 'utf8').match(/Cpus_allowed_list:\s+(\S+)/)[1].split(',').flatMap((part) => {
  const [first, last = first] = part.split('-').map(Number);
  return Array.from({ length: last - first + 1 }, (_, i) => first + i);
});
const on = (cpu, ...command) => ['taskset', '-c', String(cpu), 'valgrind', ...command];

// One capture from start to exit. Gives [[case, instructions]].
async function capture(exe, cpu, page) {
  const out = fs.mkdtempSync(path.join(work, 'out-'));
  const [cmd, ...args] = on(cpu, '--tool=cachegrind', '--cache-sim=no', '--cachegrind-out-file=/dev/null', exe, 'capture',
    `file://${path.join(work, `${page}.html`)}`, '--viewport', '1280x720', '--dpr', '1', '--wait', 'load', '--out', out);
  const child = spawn(cmd, args, { stdio: ['ignore', 'ignore', 'pipe'] });
  let text = '';
  child.stderr.on('data', (d) => { text += d; });
  const code = await new Promise((r) => { child.on('close', r); });
  // One count for each process. Beside the program there is the helper that sets up its sandbox.
  const n = Math.max(...[...text.matchAll(/I\s+refs:\s+([\d,]+)/g)].map((m) => Number(m[1].replaceAll(',', ''))));
  if (code !== 0 || !(n > 0) || !fs.existsSync(path.join(out, 'screenshot.png'))) throw new Error(`capture of ${page} ended with ${code}: ${text.slice(-300)}`);
  limits.set(`capture ${page}`, LIMIT);
  return [[`capture ${page}`, n]];
}

// The servers don't end with this script by themselves.
const running = new Set();
for (const signal of ['SIGINT', 'SIGTERM']) process.on(signal, async () => { await Promise.all([...running].map((s) => s.stop())); fs.rmSync(work, { recursive: true, force: true }); process.exit(1); });

// Functions of V8 that run only when it looks through the whole heap, as callgrind writes them down.
const COLLECTS = /^c?fn=.*(?:ConcurrentMarking::RunMajor|IncrementalMarking::Start\(|MarkCompactCollector::CollectGarbage|Sweeper::RawSweep)/m;

// A server whose steps are counted one by one, all threads together. A step ends when the program has gone
// idle, so that what it puts off until then counts too.
class Counted {
  // `later` starts without counting, which is twice as fast, until `count` is called.
  static async start(exe, cpu, later) {
    const self = new Counted();
    self.server = await Server.start({ name: path.basename(exe), patience: 60000, serve: (port, dir) => on(cpu, '--tool=callgrind',
      '--smc-check=all-non-file', `--instr-atstart=${later ? 'no' : 'yes'}`, `--callgrind-out-file=${path.join(dir, 'count')}`, `--vgdb-prefix=${path.join(dir, 'vgdb')}`, exe, 'serve', '--port', String(port)) });
    running.add(self.server);
    self.counts = [];
    return self;
  }

  control(...what) {
    const r = spawnSync('callgrind_control', [`--vgdb-prefix=${path.join(this.server.dir, 'vgdb')}`, ...what, String(this.server.child.pid)], { encoding: 'utf8' });
    if (r.status !== 0) throw new Error(`callgrind_control ${what.join(' ')}: ${r.error ?? r.stderr}`);
  }

  async count() { await this.idle(); this.control('-i', 'on'); }

  // Until the program has done nothing for so many ms.
  async idle(ms = 400) {
    const used = () => { const f = fs.readFileSync(`/proc/${this.server.child.pid}/stat`, 'utf8').split(') ')[1].split(' '); return Number(f[11]) + Number(f[12]); };
    for (let before = used(), calm = 0; calm * 50 < ms;) {
      await sleep(50);
      const now = used();
      calm = now === before ? calm + 1 : 0;
      before = now;
    }
  }

  // What `act` costs, and whether V8 looked through the whole heap meanwhile.
  async cost(name, act) {
    this.control('-z');
    await act();
    await this.idle();
    const { dir } = this.server, old = new Set(fs.readdirSync(dir));
    this.control('-d');
    let n = 0, collected = false;
    for (const f of fs.readdirSync(dir)) {
      if (old.has(f)) continue;
      const text = fs.readFileSync(path.join(dir, f), 'utf8');
      n += Number(text.match(/^(?:totals|summary): (\d+)/m)?.[1] ?? 0);
      collected ||= COLLECTS.test(text);
    }
    if (!n) throw new Error(`${name}: valgrind wrote no count`);
    return { n, collected };
  }

  async step(name, limit, act) {
    limits.set(name, limit);
    // Else a step sometimes pays for the garbage of the one before.
    if (this.page.session) await this.page.send('HeapProfiler.collectGarbage');
    await this.idle();
    this.counts.push([name, (await this.cost(name, act)).n]);
  }

  // The same thing done `times` times, `act(i)` after `before(i)`, each counted by itself. That keeps out what the program
  // does by the clock, since an app gets through five hovers at once, but valgrind needs 5 to 15 s for them:
  // - After 2 s of rest the program lets go of what only the next picture would use, so that one costs a half more.
  //   `before` draws one, and draws again if it then took long to get idle.
  // - V8 looks through the whole heap 8 s after it last did. If it does so while we count, we count again. What makes
  //   it collect every time still counts.
  async turns(name, limit, times, before, act) {
    limits.set(name, limit);
    await this.page.send('HeapProfiler.collectGarbage');
    let sum = 0;
    for (let i = 0; i < times; i++) {
      let least = Infinity;
      for (let tries = 0, collected = true; collected && tries < 4; tries++) {
        for (let draws = 0, late = true; late && draws < 4; draws++) {
          await before(i);
          const drawn = Date.now();
          await this.idle();
          late = Date.now() - drawn > 1500;
        }
        const c = await this.cost(name, () => act(i));
        least = Math.min(least, c.n);
        collected = c.collected;
      }
      sum += least;
    }
    this.counts.push([name, sum]);
  }
}

async function session(exe, cpu, steps, later = false) {
  const c = await Counted.start(exe, cpu, later);
  try {
    const page = c.page = await Page.open(c.server);
    await steps(c, page);
    page.close();
    return c.counts;
  } finally { running.delete(c.server); await c.server.stop(); }
}
const viewport = (page) => page.send('Emulation.setDeviceMetricsOverride', { width: 1440, height: 1000, deviceScaleFactor: 1, mobile: false });

const usePage = (exe, cpu) => session(exe, cpu, async (c, page) => {
  await c.step('open a page', LIMIT, () => page.create());
  await viewport(page);
  await c.step('go to a shop', LIMIT, () => page.goto(SHOP));
  // After an answer the browser looks once more for work, unless the next command is there already. How often that
  // is depends on the machine. It looks again after 30 ms, so each command waits for both.
  await c.step('evaluate, 100 times', LIMIT_WIDE, async () => { for (let i = 0; i < 100; i++) { await page.eval('document.title'); await sleep(40); } });
  await page.goto(`file://${path.join(work, 'blank.html')}`);
  const run = (body) => page.eval(`(() => { const root = document.body; ${body} })()`);
  await c.step('build 5,000 rows', LIMIT, () => run(`for (let i = 0; i < 5000; i++) { const d = document.createElement('div'); d.className = 'row r' + i % 10;
    const s = document.createElement('span'); s.textContent = 'Item ' + i; d.append(s); root.append(d); } return root.offsetHeight`));
  await c.step('read the tree', LIMIT, () => run(`let n = 0; const walk = (e) => { n += e.tagName.length + e.className.length + e.childNodes.length;
    for (let c = e.firstElementChild; c; c = c.nextElementSibling) walk(c); }; walk(root); return n`));
  await c.step('50 selectors', LIMIT, () => run("let n = 0; for (let i = 0; i < 50; i++) n += root.querySelectorAll('.r' + i % 10 + ' > span').length; return n"));
  await c.step('innerHTML of 2,000 rows', LIMIT, () => run(`root.innerHTML = Array.from({ length: 2000 }, (_, i) => '<div class="row r' + i % 10 + '"><span>Item ' + i + '</span></div>').join('');
    return root.offsetHeight`));
});

const useReact = (site) => (exe, cpu) => session(exe, cpu, async (c, page) => {
  const frame = () => page.eval('new Promise((r) => { requestAnimationFrame(() => requestAnimationFrame(() => r(1))); })', true);
  // The app says itself when it is ready. A question costs a hundredth of a percent of the loading.
  const ready = async () => { while (!(await page.eval("document.querySelector('output')?.textContent === 'ready'"))) await sleep(250); };
  const shot = () => page.send('Page.captureScreenshot', { format: 'png' });
  const mouse = (type, x, y, more) => page.send('Input.dispatchMouseEvent', { type, x, y, ...more });
  const middle = (at) => page.eval(`(() => { const e = document.querySelector('${at}'); e.scrollIntoView({ block: 'center' });
    const b = e.getBoundingClientRect(); return [b.x + b.width / 2, b.y + b.height / 2]; })()`);
  await page.create();
  await viewport(page);
  await page.goto(`${site.url}?rows=1000`);
  await ready();
  // Once before counting, so that the first time doesn't count.
  const chart = '[aria-label="Traffic by day"]', table = '[role=table]';
  let [x, y] = await middle(chart);
  const hover = async (i) => { await mouse('mouseMoved', x + i * 8, y); await frame(); await shot(); };
  for (let i = 1; i < 4; i++) await hover(-i);
  // The browser stops a script after 15 s, which leaves a page that is half built and cheap to draw.
  if (!(await page.eval(`document.querySelector('${chart}').textContent.includes('Users')`))) throw new Error('the chart shows nothing when hovered, so the React page is broken, or a script of it took over 15 s on this machine');
  await c.count();
  await c.turns('hover a React chart, 5 points', LIMIT_WIDE, 5, (i) => hover(i - 1), hover);
  [x, y] = await middle(table);
  await mouse('mouseMoved', x, y);
  const top = () => page.eval(`document.querySelector('${table}').scrollTop`);
  const scroll = async () => { await mouse('mouseWheel', x, y, { deltaX: 0, deltaY: 400 }); await frame(); await shot(); };
  for (let i = 0; i < 3; i++) await scroll();
  const from = await top();
  const back = async (i) => { await page.eval(`void (document.querySelector('${table}').scrollTop = ${from + i * 400})`); await frame(); await shot(); };
  await c.turns('scroll a React table, 5 turns', LIMIT_WIDE, 5, back, scroll);
  if (await top() !== from + 2000) throw new Error(`the table scrolled from ${from} to ${await top()} instead of by 2000`);
}, true);

// The React page needs npm packages. Gives the reason if they can't be had.
async function dashboard() {
  const dir = path.join(HERE, 'dashboard');
  if (!fs.existsSync(path.join(dir, 'node_modules'))) {
    const r = spawnSync('npm', ['ci', '--no-audit', '--no-fund'], { cwd: dir, encoding: 'utf8', timeout: 120000 });
    if (r.status !== 0) return { missing: `npm ci in harness/perf/dashboard failed: ${(r.error?.message ?? r.stderr).trim().split('\n')[0]}` };
  }
  await import('./dashboard/build.mjs');
  return (await import('./dashboard/server.mjs')).start();
}

const typical = (name, a) => [...a].sort((x, y) => x - y)[lowest.has(name) ? 0 : a.length >> 1];
const counts = programs.map(() => new Map()), notes = [], problems = [];
// Counts `times` times and adds to what is there. Every processor has one at a time.
async function measure(kinds, times) {
  const jobs = Array.from({ length: times }, () => kinds.flatMap((kind) => programs.map((exe, i) => [kind, exe, i]))).flat();
  await Promise.all(processors.map(async (cpu) => {
    for (let job; (job = jobs.shift());) {
      const [kind, exe, i] = job, into = counts[i];
      try {
        for (const [name, n] of await kind.run(exe, cpu)) { kind.cases.add(name); into.set(name, [...(into.get(name) ?? []), n]); }
      } catch (e) {
        // An older program need not know everything that a case asks for.
        (i === counts.length - 1 ? problems : notes).push(`${exe}, ${kind.name}: ${e.message}`);
      }
    }
  }));
}

const saved = o.browser && fs.existsSync(EXPECTED) ? JSON.parse(fs.readFileSync(EXPECTED, 'utf8')) : { millions: {} };
const millions = (n) => Math.round(n / 1e4) / 100;
const shown = (n) => (n === undefined ? '-' : n.toFixed(2));
const worse = (x) => x.growth > x.limit && x.is - x.was > LEAST;
const better = (x) => x.growth < -x.limit && x.was - x.is > LEAST;
// What was counted, beside what it should be. Both in millions.
function results() {
  const now = counts.at(-1), before = o.browser ? new Map(Object.entries(saved.millions)) : new Map([...counts[0]].map(([k, a]) => [k, millions(typical(k, a))]));
  return [...new Set([...before.keys(), ...now.keys()])].map((name) => {
    const was = before.get(name), is = now.has(name) ? millions(typical(name, now.get(name))) : undefined;
    const growth = was === undefined || is === undefined ? undefined : (is / was - 1) * 100;
    return { name, was, is, growth, limit: o.browser ? limits.get(name) : most };
  }).filter((x) => x.is !== undefined || !o.browser);
}

let site;
try {
  for (const [page, html] of Object.entries(PAGES)) fs.writeFileSync(path.join(work, `${page}.html`), html.replace('</title>', `</title>${FONT}`));
  fs.writeFileSync(path.join(work, 'inter.woff2'), font);
  const kinds = [], add = (name, run) => kinds.push({ name, run, cases: new Set() });
  if (groups.includes('react')) {
    site = await dashboard();
    if (site.missing) notes.push(`SKIPPED: the steps on a React page were not counted. ${site.missing}`); else add('React page', useReact(site));
  }
  if (groups.includes('page')) add('page', usePage);
  // Largest first, so that no processor waits long at the end.
  if (groups.includes('capture')) for (const page of ['rows-20000', 'rows-1000', 'nested-50', 'blank']) add(`capture ${page}`, (exe, cpu) => capture(exe, cpu, page));
  await measure(kinds, runs);
  // V8 sometimes collects garbage once more. So count again before calling something worse or better.
  const doubtful = o.update ? [] : results().filter((x) => worse(x) || better(x)).map((x) => x.name);
  if (doubtful.length) await measure(kinds.filter((k) => doubtful.some((name) => k.cases.has(name))), runs + 1);
} finally {
  site?.stop?.();
  fs.rmSync(work, { recursive: true, force: true, maxRetries: 5 });
}
if (o.raw) for (const [name, a] of counts.at(-1)) console.log(`${name}: ${a.map((n) => shown(millions(n))).join(' ')}`);

const all = results(), FILE = path.relative(process.cwd(), EXPECTED), signed = (n) => `${n >= 0 ? '+' : ''}${n.toFixed(1)}%`;
const table = `### Millions of instructions\n\n| Case | ${o.browser ? 'Expected' : 'Before'} | ${o.browser ? 'Now' : 'After'} | Change |\n| --- | ---: | ---: | ---: |\n${
  all.map((x) => `| ${x.name} | ${shown(x.was)} | ${shown(x.is)} | ${x.growth === undefined ? '-' : signed(x.growth)} |`).join('\n')}\n`;
console.log(table);
if (process.env.GITHUB_STEP_SUMMARY) fs.appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${table}\n${notes.join('\n')}\n`);
for (const n of notes) console.log(process.env.GITHUB_ACTIONS ? `::warning::${n}` : n);

if (o.update) {
  if (problems.length) { console.error(`${problems.join('\n')}\n${FILE} was not written.`); process.exit(1); }
  // Noise stays out of the file, so that two changes that cost nothing don't both rewrite it.
  const kept = Object.fromEntries(all.map((x) => [x.name, Math.abs(x.growth ?? 100) < 1 ? x.was : x.is]));
  fs.writeFileSync(EXPECTED, `${JSON.stringify({ build: 'tools/build.sh on Linux x64', millions: { ...saved.millions, ...kept } }, null, 2)}\n`);
  console.log(`wrote ${FILE}`);
} else {
  if (o.browser) {
    for (const x of all) {
      if (x.was === undefined) problems.push(`${x.name}: not in ${FILE}. Add it with --update.`);
      else if (x.growth < -50) problems.push(`${x.name}: ${shown(x.was)} -> ${shown(x.is)} million instructions, less than half. The check has probably lost sight of the program. If it's true, write it down with --update.`);
      else if (better(x)) console.log(`${x.name}: ${signed(x.growth)}, which is better. Please write it down with --update, so that it stays.`);
    }
  }
  for (const x of all) if (worse(x)) problems.push(`${x.name}: ${shown(x.was)} -> ${shown(x.is)} million instructions, ${signed(x.growth)}. The limit is ${x.limit}%.`);
  if (problems.length) {
    console.error(problems.join('\n'));
    if (o.browser && all.some(worse)) console.error('Find what costs more. If it is worth it, run this with --update, commit the file and say why in the pull request.');
    process.exit(1);
  }
}
