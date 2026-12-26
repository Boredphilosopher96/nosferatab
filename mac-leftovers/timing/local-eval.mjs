// Local, not committed: how long the 1st, 2nd and 6th evaluate after a load take, on pages with and without a script.
import http from 'node:http'; import fs from 'node:fs';
import { subjects, Server, Page } from './browsers.mjs';
const own = process.argv[2], N = 60, wait = (ms) => new Promise((r) => setTimeout(r, ms));
const card = fs.readFileSync(new URL('../fixtures/00-bench/card.html', import.meta.url), 'utf8');
const s = http.createServer((q, r) => { const b = q.url === '/script' ? card + '<script>window.seen = document.querySelectorAll("*").length</script>' : card; r.writeHead(200, { 'content-type': 'text/html; charset=utf-8', 'content-length': Buffer.byteLength(b) }); r.end(b); });
await new Promise((r) => s.listen(0, '127.0.0.1', r)); const base = `http://127.0.0.1:${s.address().port}`;
const mid = (v) => [...v].sort((a, b) => a - b)[v.length >> 1].toFixed(2), best = (v) => Math.min(...v).toFixed(2), all = {};
const subj = await subjects(['nosferatab', 'lightpanda', 'chrome'], own);
for (let round = 0; round < 3; round++) for (const x of round % 2 ? [...subj].reverse() : subj) {
  const server = await Server.start(x);
  for (const path of ['/plain', '/script']) for (const [blank, pause] of [[0, 0], [10, 0], [10, 200]]) for (let i = -5; i < (pause ? N / 3 : N); i++) {
    const p = await Page.open(server); await p.create(); if (blank) await wait(blank); const g = performance.now(); await p.goto(base + path); const nav = performance.now() - g; if (pause) await wait(pause);
    const t = []; for (let k = 0; k < 6; k++) { const a = performance.now(); await p.eval('1'); t.push(performance.now() - a); }
    const early = t.early = 0; await p.destroy(); p.close();
    const key = `${path.slice(1)}, ${blank ? 'about:blank had 10 ms' : 'goto right after opening, as in perf.mjs'}, ${pause ? '200 ms after the load' : 'at once'}`;
    if (i >= 0) ((all[`${key}, goto`] ??= {})[x.id] ??= []).push(nav);
    if (i >= 0) [0, 1, 5].forEach((k) => ((all[`${key}, evaluate ${k + 1}`] ??= {})[x.id] ??= []).push(t[k]));
  }
  await server.stop();
}
console.log('median (best) ms | ' + subj.map((x) => x.id).join(' | '));
for (const [k, v] of Object.entries(all)) console.log(`${k} | ${subj.map((x) => `${mid(v[x.id])} (${best(v[x.id])})`).join(' | ')}`);
s.close();
