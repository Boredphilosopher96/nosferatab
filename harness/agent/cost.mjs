// What it costs an agent to do whole tasks through an MCP server: context, calls, time, memory and CPU.
//   npm ci --prefix harness/agent
//   node harness/agent/cost.mjs --browser out/nosferatab [--only todo,login] [--runs 5] [--show] [--json FILE] [--limits]
// With --limits, only Nosferatab does the tasks, and one that costs more than its limits fails.
import { spawn, execFileSync } from 'node:child_process';
import { createInterface } from 'node:readline';
import fs from 'node:fs';
import os from 'node:os';
import http from 'node:http';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import { getEncoding } from 'js-tiktoken';
import { TASKS } from './tasks.mjs';
import '../runner/lib/paths.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const { values: o } = parseArgs({ options: {
  browser: { type: 'string' }, chromium: { type: 'string', default: process.env.CHROMIUM }, only: { type: 'string' },
  runs: { type: 'string', default: '5' }, show: { type: 'boolean' }, json: { type: 'string' }, limits: { type: 'boolean' },
} });

const SUBJECTS = {
  nosferatab: o.browser && [path.resolve(o.browser), 'mcp'],
  playwright: !o.limits && [process.execPath, path.join(HERE, 'node_modules/@playwright/mcp/cli.js'), '--headless', '--isolated',
    ...(o.chromium ? ['--executable-path', o.chromium] : []),
    ...(process.platform === 'linux' ? ['--no-sandbox'] : [])],
};

// Claude's tokenizer isn't public. This one is close enough to compare two servers with.
const encoding = getEncoding('o200k_base');
const tokens = (s) => encoding.encode(s, 'all').length;
const median = (a) => [...a].sort((x, y) => x - y)[a.length >> 1];

function treemem() {
  const out = path.join(os.tmpdir(), 'nt-treemem');
  const source = path.join(HERE, '../perf/treemem.c');
  if (!fs.existsSync(out) || fs.statSync(out).mtimeMs < fs.statSync(source).mtimeMs) execFileSync('cc', ['-O2', '-o', out, source]);
  return out;
}

class Client {
  constructor([cmd, ...args]) {
    this.dir = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-agent-'));
    this.child = spawn(cmd, args, { cwd: this.dir, env: { ...process.env, PWD: this.dir }, stdio: ['pipe', 'pipe', 'inherit'] });
    this.exited = new Promise((r) => this.child.on('exit', r));
    this.pending = new Map();
    this.id = 0;
    createInterface({ input: this.child.stdout }).on('line', (line) => {
      const m = JSON.parse(line);
      this.pending.get(m.id)?.(m);
      this.pending.delete(m.id);
    });
    this.exited.then((code) => { for (const r of this.pending.values()) r({ error: { message: `the server ended with ${code}` } }); });
  }
  send(message) { this.child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', ...message })}\n`); }
  async ask(method, params) {
    const id = ++this.id;
    const answer = new Promise((r) => this.pending.set(id, r));
    this.send({ id, method, params });
    const m = await answer;
    if (m.error) throw new Error(m.error.message);
    return m.result;
  }
  async start() {
    const about = await this.ask('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'cost', version: '1' } });
    this.send({ method: 'notifications/initialized' });
    const { tools } = await this.ask('tools/list', {});
    // What a client hands to the model.
    return (about.instructions ?? '') + tools.map(({ name, description, inputSchema }) => JSON.stringify({ name, description, input_schema: inputSchema })).join('\n');
  }
  async stop() {
    this.child.stdin.end();
    await Promise.race([this.exited, new Promise((r) => setTimeout(r, 3000))]);
    this.child.kill('SIGKILL');
    fs.rmSync(this.dir, { recursive: true, force: true, maxRetries: 5 });
  }
}

// `@button "Save"` becomes the reference on the newest line that shows it.
function resolve(value, seen) {
  if (Array.isArray(value)) return value.map((v) => resolve(v, seen));
  if (value && typeof value === 'object') return Object.fromEntries(Object.entries(value).map(([k, v]) => [k, resolve(v, seen)]));
  if (typeof value !== 'string' || value[0] !== '@') return value;
  const line = seen.join('\n').split('\n').findLast((l) => l.includes(value.slice(1)));
  const ref = line?.match(/\[ref=(\w+)\]/)?.[1] ?? line?.slice(line.indexOf(value.slice(1)) + value.length - 1).match(/\be\d+(\.\d+)?\b/)?.[0];
  if (!ref) throw new Error(`no reference seen for ${value.slice(1)}`);
  return ref;
}

async function once(subject, task) {
  const t0 = performance.now();
  const client = new Client(SUBJECTS[subject]);
  const watch = spawn(treemem(), ['-w', '10', String(client.child.pid)], { stdio: ['pipe', 'pipe', 'inherit'] });
  let peak = '';
  watch.stdout.on('data', (d) => { peak += d; });
  const watched = new Promise((r) => watch.on('close', r));
  try {
    const list = tokens(await client.start());
    const startMs = performance.now() - t0;
    const seen = [];
    let context = 0, chars = 0, ms = 0, calls = 0;
    for (const [name, wanted, expected] of TASKS[task][subject](await address(TASKS[task].page))) {
      const args = resolve(wanted, seen);
      const from = performance.now();
      const { content, isError } = await client.ask('tools/call', { name, arguments: args });
      const took = performance.now() - from;
      ms += took;
      calls++;
      const text = content.map((c) => c.text ?? '').join('\n');
      let cost = tokens(JSON.stringify({ name, input: args })) + tokens(text);
      // Anthropic's rule for pictures: width x height / 750.
      for (const c of content) if (c.type === 'image') { const png = Buffer.from(c.data, 'base64'); cost += Math.ceil(png.readUInt32BE(16) * png.readUInt32BE(20) / 750); }
      context += cost;
      chars += text.length;
      if (o.show) console.log(`--- ${subject} ${task}: ${name} ${JSON.stringify(args)}  ${cost} tokens, ${took.toFixed(1)} ms\n${text.length > 1500 ? `${text.slice(0, 1500)}…` : text}`);
      if (isError || (expected && !text.includes(expected))) throw new Error(`${name} did not show ${expected}:\n${text.slice(0, 2000)}`);
      seen.push(text);
    }
    watch.stdin.end();
    await watched;
    const memory = JSON.parse(peak);
    return { list, context, calls, chars, startMs, ms, peakMB: memory.bytes / 1e6, cpuMs: memory.cpuMs };
  } finally {
    watch.kill();
    await client.stop();
  }
}

// The pages come from a server, because Chromium hides the rules of a file's style sheets from scripts.
const TYPES = { '.html': 'text/html', '.css': 'text/css', '.js': 'text/javascript' };
const server = http.createServer((q, a) => {
  if (q.method === 'POST') {
    let body = '';
    q.on('data', (d) => { body += d; });
    q.on('end', () => setTimeout(() => a.writeHead(body === 'open sesame' ? 200 : 401).end(), 300));
    return;
  }
  const file = path.join(HERE, 'pages', path.basename(q.url));
  if (!fs.existsSync(file)) return a.writeHead(404).end();
  a.writeHead(200, { 'content-type': TYPES[path.extname(file)] }).end(fs.readFileSync(file));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));

// The heavy app has its own server, and is built on first use.
const app = path.join(HERE, '../perf/dashboard');
let heavy;
async function address(page) {
  if (page !== 'dashboard') return `http://127.0.0.1:${server.address().port}/${page}`;
  if (!heavy) {
    if (!fs.existsSync(path.join(app, 'node_modules'))) execFileSync('npm', ['ci', '--no-audit', '--no-fund'], { cwd: app, stdio: 'inherit' });
    await import('../perf/dashboard/build.mjs');
    heavy = await (await import('../perf/dashboard/server.mjs')).start();
  }
  return heavy.url;
}

const tasks = o.only ? o.only.split(',') : Object.keys(TASKS);
const result = {};
for (const task of tasks) {
  result[task] = {};
  for (const subject of Object.keys(SUBJECTS).filter((s) => SUBJECTS[s])) {
    const runs = [];
    try {
      for (let i = 0; i < (o.show ? 1 : Number(o.runs)); i++) runs.push(await once(subject, task));
    } catch (e) {
      console.error(`${subject} can't do ${task}: ${e.message}`);
      process.exitCode = 1;
      result[task][subject] = null;
      continue;
    }
    result[task][subject] = Object.fromEntries(Object.keys(runs[0]).map((k) => [k, Math.round(median(runs.map((r) => r[k])) * 10) / 10]));
  }
}
console.log('| Task | Server | Finished | Tool list, tokens | Calls and answers, tokens | Calls | Start, ms | Calls, ms | Peak, MB | CPU, ms |\n|---|---|---|---:|---:|---:|---:|---:|---:|---:|');
for (const [task, by] of Object.entries(result)) for (const [subject, r] of Object.entries(by)) console.log(!r ? `| ${task} | ${subject} | no | | | | | | | |` : `| ${task} | ${subject} | yes | ${r.list} | ${r.context} | ${r.calls} | ${r.startMs} | ${r.ms} | ${r.peakMB} | ${r.cpuMs} |`);
for (const task of o.limits ? tasks : []) {
  for (const [what, most] of Object.entries(TASKS[task].limits ?? {})) {
    const got = result[task].nosferatab?.[what];
    if (!(got <= most)) { console.error(`${task} costs too much: ${what} is ${got}, and the limit ${most}`); process.exitCode = 1; }
  }
}
if (o.json) fs.writeFileSync(o.json, `${JSON.stringify(result, null, 1)}\n`);
server.close();
heavy?.stop();
