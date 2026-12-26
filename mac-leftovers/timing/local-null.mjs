// Local, not committed: does the document exist when the load event of goto arrives?
import { subjects, Server, Page, fetchDemo } from './browsers.mjs'; import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path';
const [own, threads, servers, count, side, who = 'nosferatab'] = process.argv.slice(2), demo = fetchDemo(), files = new Map();
const s = http.createServer((q, r) => { let p = q.url; if (p.endsWith('/')) p += 'index.html'; if (!files.has(p)) { const f = path.join(demo, p); files.set(p, fs.existsSync(f) ? fs.readFileSync(f) : null); } const b = files.get(p); r.writeHead(b ? 200 : 404, { 'content-type': p.endsWith('html') ? 'text/html' : p.endsWith('css') ? 'text/css' : p.endsWith('js') ? 'text/javascript' : 'application/json' }); r.end(b); });
await new Promise((r) => s.listen(0, '127.0.0.1', r)); const url = `http://127.0.0.1:${s.address().port}/campfire-commerce/`;
const [x] = await subjects([who], own); if (+threads) { const f = x.serve; x.serve = (p) => [...f(p), '--threads', threads]; }
let bad = 0, n = 0; const shown = [];
for (let k = 0; k < +servers; k++) {
  const server = await Server.start(x), open = [];
  const one = async (i) => {
    const p = await Page.open(server), log = [], old = p.ws.onmessage; p.ws.onmessage = (e) => { log.push([performance.now().toFixed(2), e.data.slice(0, 210)]); old(e); };
    await p.create(); if (process.env.PAUSE) await new Promise((r) => setTimeout(r, +process.env.PAUSE)); await p.goto(url); n++;
    const r = await p.eval("JSON.stringify([location.href, document.readyState, !!document.querySelector('#product-price')])");
    if (!JSON.parse(r)[2]) { bad++; if (false) shown.push(`server ${k} page ${i}: ${r}\n` + log.map((l) => l.join(' ')).join('\n')); }
    open.push(p);
  };
  for (let i = 0; i < +count; i += +side) await Promise.all(Array.from({ length: +side }, (_, j) => one(i + j)));
  for (const p of open) p.close(); await server.stop();
}
console.log(`${who}, threads ${+threads || 'default'}, ${servers} servers with ${count} pages, ${side} at a time: ${bad} of ${n} without the document`); if (shown.length) console.log(shown.join('\n---\n'));
s.close(); process.exit(0);
