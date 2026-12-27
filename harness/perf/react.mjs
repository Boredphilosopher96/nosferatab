// A React table of 10,000 rows, as on a heavy dashboard:
//
//   node harness/perf/react.mjs [--rows N] [--runs N] [--memory] [--vmmap DIR] NAME[=PATH]...
//   node harness/perf/react.mjs --memory chrome lightpanda ours=out/nosferatab
//
// React is the production build in third_party/frameworks. Only the small app in that file is replaced.
// Prints the best time of each step in ms, as "React's part + the style and layout that follow". With
// --memory it prints memory in MB after each stage instead: the whole browser's footprint, its largest
// process, and what V8 uses of its heap and holds. --vmmap also keeps macOS's own account of our process.
// On a Mac the times of a browser given by PATH are followed by the functions that took them.
import { execFileSync, spawn } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { subjects, Server, Page } from './browsers.mjs';

const args = process.argv.slice(2);
const flag = (name) => { const i = args.indexOf(name); return i >= 0 && !!args.splice(i, 1); };
const option = (name, or) => { const i = args.indexOf(name); return i < 0 ? or : args.splice(i, 2)[1]; };
const rows = +option('--rows', 10000), runs = +option('--runs', 3), vmmap = option('--vmmap'), memory = flag('--memory');

let bundle = fs.readFileSync(new URL('../../third_party/frameworks/react-app.js', import.meta.url), 'utf8');
const app = bundle.lastIndexOf('window.log=[];(0,'), end = bundle.indexOf('})();', app);
if (app < 0 || end < 0) throw new Error('react-app.js no longer ends as this script expects');
bundle = `${bundle.slice(0, app)}window.R={React:B.default,createRoot:nd.createRoot,flushSync:ed.flushSync};${bundle.slice(end)}`;

// React names its own properties with Math.random at each load. With some of these names V8 finds properties up to
// 30 ms slower in a step, in every browser, so all loads get the same.
const page = `<!DOCTYPE html><title>Customers</title>
<style>td{padding:4px;border-bottom:1px solid #ddd}.row.on{background:#eef}tr:hover td{color:blue}.id{font-weight:bold}</style>
<body><div id=root></div><script>Math.random = () => 0.123456789</script><script src=/bundle.js></script><script>
const {React, createRoot, flushSync} = R, h = React.createElement, box = document.getElementById('root');
const make = n => Array.from({length: n}, (_, i) => ({id: i, name: 'Customer ' + i, region: ['North', 'South', 'East', 'West'][i % 4], total: i * 37 % 1000, up: i % 3 == 0}));
let set, pick, all = [];
const Row = ({r, on, choose}) => h('tr', {className: on ? 'row on' : 'row', 'data-id': r.id},
  h('td', {className: 'id'}, r.id), h('td', null, h('a', {href: '#' + r.id, onClick: () => choose(r.id)}, r.name)), h('td', null, r.region),
  h('td', {style: {color: r.up ? 'green' : 'red'}}, r.total), h('td', null, h('button', {onClick: () => choose(-1), disabled: !r.up}, 'Remove')));
function List() {
  const [rows, s] = React.useState([]), [on, p] = React.useState(-1);
  set = s; pick = p;
  return h('table', null, h('tbody', null, rows.map(r => h(Row, {key: r.id, r, on: r.id == on, choose: p}))));
}
const root = createRoot(box);
flushSync(() => root.render(h(List)));
const steps = [
  ['add all rows', () => set(all)],
  ['rerender, same data', () => set(all.map(r => ({...r})))],
  ['change every 10th', k => set(all.map((r, i) => i % 10 ? r : {...r, name: r.name + ' !' + k, total: r.total + 1}))],
  ['select one row', k => pick(10 + k)],
  ['reverse', () => set([...all].reverse())],
  ['filter half', () => set(all.filter((r, i) => i % 2))],
  ['clear', () => set([])],
];
const step = (i, k) => { const a = performance.now(); flushSync(() => steps[i][1](k)); const b = performance.now(); box.offsetHeight; return [b - a, performance.now() - b]; };
const start = n => { all = make(n); };
const run = runs => { const out = {}; for (let k = 0; k < runs; k++) steps.forEach(([name], i) => (out[name] ??= []).push(step(i, k))); return JSON.stringify(out); };
// Every browser must have built the same page.
const check = () => { start(20); step(0, 0); step(3, 0); const s = [box.innerHTML.length, box.textContent.length, box.querySelectorAll('tr.on').length].join(' '); step(6, 0); return s; };
</script></body>`;
const web = http.createServer((q, r) => {
  r.setHeader('content-type', q.url === '/bundle.js' ? 'text/javascript' : 'text/html');
  r.end(q.url === '/bundle.js' ? bundle : page);
});
await new Promise((r) => web.listen(0, '127.0.0.1', r));

const MB = (n) => (n === undefined ? '-' : (n / 1048576).toFixed(0));
const children = (pid) => { try { return execFileSync('pgrep', ['-P', String(pid)], { encoding: 'utf8' }).trim().split('\n').flatMap((p) => [+p, ...children(p)]); } catch { return []; } };
async function measure(server, p, label, stage) {
  const whole = (await server.memory()).bytes;
  let largest = 0;
  for (const pid of [server.child.pid, ...children(server.child.pid)]) largest = Math.max(largest, (await Server.prototype.memory.call({ child: { pid } })).bytes);
  const heap = await p.send('Runtime.getHeapUsage').catch(() => ({}));
  if (vmmap && label !== 'chrome' && label !== 'lightpanda') {
    fs.mkdirSync(vmmap, { recursive: true });
    fs.writeFileSync(path.join(vmmap, `${label}-${stage.replaceAll(' ', '-')}.txt`), execFileSync('vmmap', ['-summary', String(server.child.pid)], { encoding: 'utf8', maxBuffer: 1 << 26 }));
  }
  return [whole, largest, heap.usedSize, heap.totalSize].map(MB).join(' / ');
}

// Adds, reverses and clears all rows for some seconds, while macOS's `sample` looks where the threads are.
async function profile(server, p) {
  const seconds = 8, end = Date.now() + (seconds + 1) * 1000;
  const child = spawn('sample', [String(server.child.pid), String(seconds), '1', '-mayDie'], { stdio: ['ignore', 'pipe', 'ignore'] });
  let text = '';
  child.stdout.on('data', (b) => { text += b; });
  const done = new Promise((r) => { child.on('close', r); child.on('error', r); });
  while (Date.now() < end) await p.eval('step(0, 0); step(4, 0); step(6, 0); 0');
  await done;
  const lines = text.slice(text.lastIndexOf('Sort by top of stack')).split('Binary Images')[0].split('\n').slice(1);
  return lines.filter((l) => /\S/.test(l)).slice(0, 70).map((l) => l.trim().replace(/\$[0-9a-f]{20,}|_[0-9a-f]{40,}/g, '').slice(0, 140));
}

const table = {}, labels = [], checks = new Set(), profiles = {};
for (const a of args) {
  const [label, own] = a.split('=');
  labels.push(label);
  const [subject] = await subjects([own ? 'nosferatab' : label], own && path.resolve(own));
  const server = await Server.start(subject);
  const put = (row, value) => { (table[row] ??= {})[label] = value; };
  try {
    const p = await Page.open(server);
    await p.create();
    await p.goto(`http://127.0.0.1:${web.address().port}/`);
    checks.add(await p.eval('check()'));
    if (memory) {
      const collect = async () => { for (let i = 0; i < 2; i++) await Promise.race([p.send('HeapProfiler.collectGarbage').catch(() => {}), new Promise((r) => setTimeout(r, 1000))]); await new Promise((r) => setTimeout(r, 1500)); };
      const stage = async (name) => put(name, await measure(server, p, label, name));
      await stage('empty table');
      await p.eval(`start(${rows}); step(0, 0); 0`); await stage('all rows added');
      await collect(); await stage('the same, collected');
      await p.eval(`step(6, 0); run(${runs})`); await stage('after all steps');
      await p.eval('start(0); 0'); await collect(); await stage('cleared, collected');
    } else {
      const times = JSON.parse(await p.eval(`start(${rows}); run(${runs})`));
      for (const name in times) put(name, times[name].reduce((x, y) => (x[0] + x[1] <= y[0] + y[1] ? x : y)).map((n) => n.toFixed(1)).join(' + '));
      if (own && process.platform === 'darwin') profiles[label] = await profile(server, p);
    }
    p.close();
  } catch (e) { put('error', e.message.split('\n')[0]); }
  await server.stop();
}
if (checks.size > 1) console.log('The browsers built different pages:', [...checks].join(' | '));
console.log(`| ${rows} rows, ${memory ? 'MB: all / largest process / heap used / heap held' : `best of ${runs}, ms: React + layout`} | ${labels.join(' | ')} |\n|---|${labels.map(() => '---:|').join('')}`);
for (const row in table) console.log(`| ${row} | ${labels.map((l) => table[row][l] ?? '-').join(' | ')} |`);
for (const label in profiles) console.log(`\nWhere ${label} spent its time, in samples of 1 ms:\n\n\`\`\`\n${profiles[label].join('\n')}\n\`\`\``);
process.exit(0);
