// Starts the browser, talks CDP or MCP to it and reads its memory. Linux only, for /proc.
import { spawn } from 'node:child_process';
import { readFileSync, readdirSync } from 'node:fs';
import { createServer } from 'node:http';
import { createHash } from 'node:crypto';

export const sleep = ms => new Promise(r => setTimeout(r, ms));

/** Memory in kB, threads and open files of a process. */
export function sample(pid) {
  const s = readFileSync(`/proc/${pid}/status`, 'utf8');
  const n = k => +s.match(new RegExp(`${k}:\\s+(\\d+)`))[1];
  return { rss: n('VmRSS'), data: n('VmData'), threads: n('Threads'), files: readdirSync(`/proc/${pid}/fd`).length };
}

/** Memory in kB of a process and all that it started, since other browsers have several. */
function whole(pid) {
  let rss = sample(pid).rss;
  for (const task of readdirSync(`/proc/${pid}/task`)) {
    for (const child of readFileSync(`/proc/${pid}/task/${task}/children`, 'utf8').split(' ')) {
      try { if (child) rss += whole(child); } catch { /* it ended */ }
    }
  }
  return rss;
}

/** The process, which is killed when it takes more than `cap` MB with its children. */
class Process {
  constructor(path, args, cap) {
    const env = Object.fromEntries(Object.entries(process.env).filter(([k]) => !/_proxy$/i.test(k)));
    this.child = spawn(path, args, { env, stdio: ['pipe', 'pipe', 'pipe'] });
    this.pid = this.child.pid;
    this.log = '';
    this.peak = 0;
    this.ended = new Promise(r => this.child.on('exit', (code, signal) => { this.over = signal ?? `exit code ${code}`; r(); }));
    this.child.stderr.on('data', d => { this.log = (this.log + d).slice(-20000); });
    this.child.stdin.on('error', () => {});
    this.guard = setInterval(() => {
      try {
        const rss = whole(this.pid);
        this.peak = Math.max(this.peak, rss);
        if (rss > cap * 1024) { this.capped = true; this.child.kill('SIGKILL'); }
      } catch { /* it ended */ }
    }, 20);
  }
  async close() {
    clearInterval(this.guard);
    this.child.kill('SIGKILL');
    await this.ended;
  }
}

class Calls {
  constructor(p) { this.p = p; this.next = 0; this.open = new Map(); p.ended.then(() => this.fail()); }
  fail() { for (const c of this.open.values()) c.no(new Error(`the browser ended: ${this.p.capped ? 'over the memory cap' : this.p.over}\n${this.p.log.slice(-1500)}`)); this.open.clear(); }
  add(id) { return new Promise((yes, no) => { if (this.p.over) no(new Error(`the browser ended: ${this.p.over}`)); this.open.set(id, { yes, no }); }); }
  settle(m) {
    const c = this.open.get(m.id);
    this.open.delete(m.id);
    if (m.error) c?.no(new Error(m.error.message)); else c?.yes(m.result);
  }
}

/** `nosferatab serve`, or any browser that takes `args` and prints where it listens. */
export async function serve(path, { cap = 2048, args = ['serve', '--port', '0'] } = {}) {
  const p = new Process(path, args, cap);
  const url = await new Promise((yes, no) => {
    const t = setInterval(() => {
      const m = p.log.match(/ws:\S+/);
      if (m) { clearInterval(t); yes(m[0]); } else if (p.over) { clearInterval(t); no(new Error(`no start: ${p.over} ${p.log}`)); }
    }, 10);
  });
  const ws = new WebSocket(url);
  await new Promise((yes, no) => { ws.onopen = yes; ws.onerror = no; });
  const calls = new Calls(p);
  const listeners = new Set();
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) calls.settle(m); else for (const f of [...listeners]) f(m);
  };
  const send = (method, params = {}, sessionId) => {
    const id = ++calls.next;
    const done = calls.add(id);
    ws.send(JSON.stringify({ id, method, params, sessionId }));
    return done;
  };
  const until = test => new Promise(r => { const f = m => { if (test(m)) { listeners.delete(f); r(m); } }; listeners.add(f); });
  const page = async browserContextId => {
    const { targetId } = await send('Target.createTarget', { url: 'about:blank', browserContextId });
    const { sessionId } = await send('Target.attachToTarget', { targetId, flatten: true });
    const s = (method, params) => send(method, params, sessionId);
    await Promise.all([s('Page.enable'), s('Runtime.enable')]);
    // The load of the next document. The one before may still have to report its own.
    const arrival = () => {
      let is_new = false;
      return until(m => {
        if (m.sessionId !== sessionId) return false;
        is_new ||= m.method === 'Page.frameNavigated';
        return is_new && m.method === 'Page.loadEventFired';
      });
    };
    return {
      targetId, sessionId, send: s,
      on: f => { const g = m => { if (m.sessionId === sessionId) f(m); }; listeners.add(g); return () => listeners.delete(g); },
      async go(url) {
        const loaded = arrival();
        const r = await s('Page.navigate', { url });
        if (r.errorText) throw new Error(`${url}: ${r.errorText}`);
        await loaded;
      },
      async reload() {
        const loaded = arrival();
        await s('Page.reload');
        await loaded;
      },
      async run(source) {
        const r = await s('Runtime.evaluate', { expression: source, awaitPromise: true, returnByValue: true });
        if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text);
        return r.result.value;
      },
      close: () => send('Target.closeTarget', { targetId }),
    };
  };
  return { p, pid: p.pid, send, page, close: () => p.close() };
}

/** `nosferatab mcp`. */
export async function mcp(path, { cap = 2048 } = {}) {
  const p = new Process(path, ['mcp'], cap);
  const calls = new Calls(p);
  let rest = '';
  p.child.stdout.on('data', d => {
    const lines = (rest + d).split('\n');
    rest = lines.pop();
    for (const l of lines) if (l) { const m = JSON.parse(l); if (m.id) calls.settle(m); }
  });
  const say = m => p.child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', ...m })}\n`);
  const send = (method, params) => { const id = ++calls.next; const done = calls.add(id); say({ id, method, params }); return done; };
  await send('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'endurance', version: '1' } });
  say({ method: 'notifications/initialized' });
  const tool = async (name, args = {}) => {
    const r = await send('tools/call', { name, arguments: args });
    if (r.isError) throw new Error(`${name}: ${JSON.stringify(r.content)}`);
    return r.content;
  };
  return { p, pid: p.pid, tool, close: () => p.close() };
}

/** A local server. `files` maps a path to [type, body]. /hang never answers, /drip never ends, and WebSockets only say goodbye. */
export async function host(files) {
  const open = new Set();
  const server = createServer((q, r) => {
    const path = q.url.split('?')[0];
    if (path === '/hang') return;
    if (path === '/drip' || path === '/flood') {
      r.writeHead(200, { 'content-type': 'text/plain' });
      const chunk = Buffer.alloc(path === '/drip' ? 100 : 65536, 'x');
      const more = () => { while (!r.destroyed && r.write(chunk)) if (path === '/drip') break; };
      r.on('drain', more);
      more();
      return;
    }
    const f = files[path];
    r.writeHead(f ? 200 : 404, { 'content-type': f?.[0] ?? 'text/plain', 'cache-control': 'no-store', 'access-control-allow-origin': '*' });
    r.end(f?.[1] ?? '');
  });
  server.on('connection', s => { open.add(s); s.on('close', () => open.delete(s)); s.on('error', () => {}); });
  server.on('upgrade', (q, s) => {
    const key = createHash('sha1').update(q.headers['sec-websocket-key'] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
    s.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${key}\r\n\r\n`);
    // A goodbye gets one back.
    s.on('data', d => { if ((d[0] & 15) === 8) s.end(Buffer.from([0x88, 0])); });
  });
  await new Promise(r => server.listen(0, '127.0.0.1', r));
  return { url: `http://127.0.0.1:${server.address().port}`, close() { for (const s of open) s.destroy(); server.close(); } };
}
