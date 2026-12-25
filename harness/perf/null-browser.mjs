#!/usr/bin/env node
// A browser that does nothing: it answers every CDP command at once and makes the same requests as
// the campfire page. What it takes is the cost of the test client, the sockets and the web server,
// which is the floor under every other browser's time. Node.js is not the fastest server, so a
// native browser can come a little below it.
import crypto from 'node:crypto';
import http from 'node:http';

const port = Number(process.argv[process.argv.indexOf('--port') + 1]);
const agent = new http.Agent({ keepAlive: true });
const get = (url) => new Promise((resolve, reject) => {
  http.get(url, { agent }, (r) => { const all = []; r.on('data', (d) => all.push(d)).on('end', () => resolve(Buffer.concat(all).toString())); }).on('error', reject);
});
const PAGE = JSON.stringify({ name: '', price: '$244.99', related: [1, 2, 3], reviews: [1, 2, 3] });

function frame(text) {
  const body = Buffer.from(text), n = body.length;
  const head = n < 126 ? Buffer.from([0x81, n]) : Buffer.from([0x81, 126, n >> 8, n & 255]);
  return Buffer.concat([head, body]);
}
const server = http.createServer((req, res) => {
  res.end(JSON.stringify({ Browser: 'null', webSocketDebuggerUrl: `ws://127.0.0.1:${port}/` }));
});
server.on('upgrade', (req, socket) => {
  const accept = crypto.createHash('sha1').update(`${req.headers['sec-websocket-key']}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`).digest('base64');
  socket.setNoDelay(true);
  socket.on('error', () => {});
  socket.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`);
  const send = (m) => socket.write(frame(JSON.stringify(m)));
  let ready = false;
  const handle = async ({ id, method, params, sessionId }) => {
    const done = (result = {}) => send({ id, result, sessionId });
    if (method === 'Target.createBrowserContext') return done({ browserContextId: 'c' });
    if (method === 'Target.createTarget') return done({ targetId: 't' });
    if (method === 'Target.attachToTarget') return done({ sessionId: 's' });
    if (method === 'Page.navigate') {
      ready = false;
      await get(params.url);
      done({ frameId: 'f', loaderId: 'l' });
      if (params.url.includes('campfire')) {
        await Promise.all([get(`${params.url}script.js`), get(`${params.url}style.css`)]);
        Promise.all([get(`${params.url}json/product.json`), get(`${params.url}json/reviews.json`)]).then(() => { ready = true; });
      }
      return send({ method: 'Page.loadEventFired', params: { timestamp: 0 }, sessionId });
    }
    if (method === 'Runtime.evaluate') {
      return done({ result: { value: params.expression.startsWith('JSON') ? PAGE : params.expression.includes('#product') ? ready : 1 } });
    }
    return done();
  };
  let left = Buffer.alloc(0);
  socket.on('data', (d) => {
    left = Buffer.concat([left, d]);
    while (left.length >= 6) {
      let n = left[1] & 127, at = 2;
      if (n === 126) { n = left.readUInt16BE(2); at = 4; } else if (n === 127) { n = Number(left.readBigUInt64BE(2)); at = 10; }
      if (left.length < at + 4 + n) break;
      const mask = left.subarray(at, at + 4), body = Buffer.from(left.subarray(at + 4, at + 4 + n));
      for (let i = 0; i < n; i++) body[i] ^= mask[i & 3];
      const op = left[0] & 15;
      left = left.subarray(at + 4 + n);
      if (op === 1) handle(JSON.parse(body)).catch(() => socket.destroy()); else if (op === 8) socket.end();
    }
  });
});
server.listen(port, '127.0.0.1');
