// Where the late frames of a live view lose their time. Needs a program built with times.patch.
//   harness/perf/late-frames/run.sh
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { Page, Server, subjects } from '../browsers.mjs';
import { FIXTURES } from '../../runner/lib/paths.mjs';

const [browser] = process.argv.slice(2);
const now = () => performance.timeOrigin + performance.now();
const nap = (ms) => new Promise((r) => setTimeout(r, ms));
const q = (list, p) => { const l = [...list].sort((a, b) => a - b); return (l[Math.min(l.length - 1, Math.floor(l.length * p))] ?? NaN).toFixed(2).padStart(7); };

// With `ping` other questions arrive about every 2 ms, so no thread sleeps for long.
async function run(server, title, { ping }) {
  const page = await Page.open(server), rows = [], late = [];
  await page.create();
  await page.send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
  await page.goto(pathToFileURL(path.join(FIXTURES, '00-bench/card.html')).href);
  let got, frames = 0;
  page.waiters.set('Page.screencastFrame', (f) => { got(f.metadata, now(), f.sessionId); });
  const next = () => new Promise((r) => { got = (m, t, id) => { frames++; page.send('Page.screencastFrameAck', { sessionId: id }); r({ m, t }); }; });
  let first = next();
  await page.send('Page.startScreencast', { format: 'png', everyNthFrame: 1 });
  await first;
  got = (m, t, id) => page.send('Page.screencastFrameAck', { sessionId: id });
  await nap(300);
  let on = true;
  const pings = (async () => { while (ping && on) { await page.send('Browser.getVersion', {}, null); await nap(1); } })();
  let before = 0;
  for (let i = 0; i < 600; i++) {
    const n = next(), change = now();
    let answered = 0;
    page.eval(`document.querySelector('.card').style.background = 'rgb(${i % 250 + 1}, 200, ${i / 250 | 0})'`).then(() => { answered = now(); });
    const { m, t } = await n;
    rows.push({ due: m.deviceWidth, change, answered: answered || t, began: m.deviceHeight, ended: m.scrollOffsetX, woke: m.scrollOffsetY, sent: m.timestamp, got: t, period: t - before });
    before = t;
  }
  on = false; await pings;
  rows.splice(0, 5);
  const steps = [
    ['asked for the change, after it was due', (r) => r.change - r.due],
    ['ask to drawing began', (r) => r.began - r.change],
    ['drawing', (r) => r.ended - r.began],
    ['drawn, before it was due', (r) => r.due - r.ended],
    ['woke, after it was due and drawn', (r) => r.woke - Math.max(r.due, r.ended)],
    ['sent to received', (r) => r.got - r.sent],
    ['from frame to frame', (r) => r.period],
  ];
  const slow = rows.filter((r) => r.period > 19);
  console.log(`\n${title}: ${rows.length} frames, ${slow.length} more than 19 ms after the one before\n${'ms'.padEnd(42)}  median    P95     P99 | median of the slow ones`);
  for (const [name, f] of steps) console.log(name.padEnd(42), q(rows.map(f), 0.5), q(rows.map(f), 0.95), q(rows.map(f), 0.99), '|', q(slow.map(f), 0.5));
  console.log('the first slow ones, ms after each was due: asked, began, ended, woke, sent, received');
  for (const r of slow.slice(0, 12)) console.log(['change', 'began', 'ended', 'woke', 'sent', 'got'].map((k) => (r[k] - r.due).toFixed(2).padStart(8)).join(' '));
  page.close();
}

const [subject] = await subjects(['nosferatab'], path.resolve(browser));
for (const [title, how] of [['As in perf.mjs', { ping: false }], ['With another question every 2 ms', { ping: true }]]) {
  const server = await Server.start(subject);
  try { await run(server, title, how); } finally { await server.stop(); }
}
// How late the system wakes a thread that waits for the same time.
const over = [];
for (let i = 0; i < 300; i++) { const t = now(); await nap(10); over.push(now() - t - 10); }
console.log(`\nNode's own wait of 10 ms ends late by ${q(over, 0.5)} at the median, ${q(over, 0.95)} at P95`);
process.exit(0);
