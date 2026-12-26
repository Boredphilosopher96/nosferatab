// Serves the built app and its data from memory. `start` gives the address.
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { live, report } from './data.mjs';

const dist = path.join(path.dirname(fileURLToPath(import.meta.url)), 'dist');
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.woff2': 'font/woff2' };

export async function start(port = 0) {
  const files = new Map(fs.readdirSync(dist).map((f) => [`/${f}`, fs.readFileSync(path.join(dist, f))]));
  const reports = new Map();
  const server = http.createServer((q, a) => {
    const url = new URL(q.url, 'http://x');
    const json = (body) => { a.writeHead(200, { 'content-type': 'application/json' }); a.end(body); };
    if (url.pathname === '/api/report') {
      const rows = Math.min(1e6, Number(url.searchParams.get('rows') ?? 100000));
      if (!reports.has(rows)) reports.set(rows, Buffer.from(JSON.stringify(report(rows))));
      return json(reports.get(rows));
    }
    if (url.pathname === '/api/live') return json(JSON.stringify(live(Number(url.searchParams.get('tick') ?? 0))));
    const name = url.pathname === '/' ? '/index.html' : url.pathname, body = files.get(name);
    if (!body) { a.writeHead(404); return a.end(); }
    a.writeHead(200, { 'content-type': TYPES[path.extname(name)] ?? 'application/octet-stream' });
    return a.end(body);
  });
  await new Promise((r) => server.listen(port, '127.0.0.1', r));
  return { url: `http://127.0.0.1:${server.address().port}/`, stop: () => { server.closeAllConnections(); server.close(); } };
}

if (process.argv[1] === fileURLToPath(import.meta.url)) console.log((await start(Number(process.argv[2] ?? 8123))).url);
