// Runs every example against a browser, and every block of the docs marked `<!-- check -->`.
//   node examples/check.mjs --browser out/nosferatab [--only table,docs]
import { execFile, spawn } from 'node:child_process';
import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import { Mcp } from './mcp.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.dirname(HERE);
const APP = path.join(HERE, 'app');
const { values: o } = parseArgs({ options: { browser: { type: 'string', default: path.join(ROOT, 'out/nosferatab') }, only: { type: 'string' } } });
const browser = path.resolve(o.browser);
const DOCS = ['README.md', 'docs/getting-started.md', 'examples/README.md'];
// These name files of the source, which a build doesn't have any more.
const NEEDS_SOURCE = ['compare', 'slow'];
// These measure time, so they run after the others, alone.
const ALONE = ['slow'];
const LIMIT_MS = 60_000;

const runFiles = fs.readdirSync(HERE).filter((f) => f.endsWith('.json'));

const started = [];
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'nosferatab-examples-'));
let folders = 0;
function folder() {
  const dir = path.join(work, String(++folders));
  fs.mkdirSync(dir);
  return dir;
}

function command(cmd, args, options = {}) {
  return new Promise((done) => {
    const child = execFile(cmd, args, { timeout: LIMIT_MS, maxBuffer: 1 << 26, ...options, env: { ...process.env, ...options.env } }, (error, out, err) => {
      // A program that crashed says nothing itself.
      const end = !error ? '' : error.killed ? `stopped after ${options.timeout ?? LIMIT_MS} ms` : error.signal ? `ended by ${error.signal}` : `exit code ${error.code}`;
      done({ ok: !error, out, err: error ? `${err}${path.basename(cmd)}: ${end}` : err });
    });
    child.stdin.on('error', () => {});
    child.stdin.end(options.input ?? '');
  });
}

function freePort() {
  return new Promise((done, fail) => {
    const s = net.createServer().on('error', fail).listen(0, () => {
      const { port } = s.address();
      s.close(() => done(port));
    });
  });
}

// Starts a program that serves, and answers its address once it does.
async function serve(cmd, args, url, cwd) {
  const child = spawn(cmd, args, { cwd, stdio: ['ignore', 'pipe', 'pipe'] });
  started.push(child);
  let words = '';
  let gone = false;
  child.stdout.on('data', (d) => { words += d; });
  child.stderr.on('data', (d) => { words += d; });
  child.on('exit', () => { gone = true; });
  for (let i = 0; i < 200 && !gone; i++) {
    if (await fetch(url).then((r) => r.ok, () => false)) return url;
    await new Promise((r) => setTimeout(r, 50));
  }
  throw new Error(`${path.basename(args[0] ?? cmd)} did not start:\n${words}`);
}

const cut = (text) => (text.length > 1500 ? `${text.slice(0, 1500)}…` : text);
const list = (x) => (x === undefined ? [] : [x].flat());

// Does the steps of a run file. Throws with the step that went wrong.
async function run(file, text) {
  const cwd = folder();
  const { steps } = JSON.parse(text);
  const bad = (i, why, answer) => new Error(`${file}, step ${i + 1} (${steps[i].tool}): ${why}. The answer was:\n${cut(answer)}`);
  if (hasRun) {
    const { out, err } = await command(browser, ['run', '--json', '-'], { cwd, input: text });
    let report;
    try { report = JSON.parse(out); } catch { throw new Error(`${file}: ${err || out}`); }
    if (!report.ok) throw bad(Math.max(report.steps.length - 1, 0), report.error ?? 'failed', report.steps.at(-1)?.answer ?? '');
    if (report.steps.length !== steps.length) throw new Error(`${file}: only ${report.steps.length} of ${steps.length} steps ran`);
    return;
  }
  const mcp = new Mcp(browser, cwd);
  try {
    await mcp.start();
    for (const [i, { tool, args, expect }] of steps.entries()) {
      const { text: answer, failed } = await mcp.call(tool, args);
      if (failed) throw bad(i, 'failed', answer);
      const missing = list(expect).filter((e) => !answer.includes(e));
      if (missing.length) throw bad(i, `${missing.map((m) => JSON.stringify(m)).join(' and ')} is missing`, answer);
    }
  } finally {
    await mcp.stop();
  }
}

// The marked blocks of a document: { at, kind, text }.
function blocks(file) {
  const text = fs.readFileSync(path.join(ROOT, file), 'utf8');
  const found = [];
  for (const m of text.matchAll(/<!-- check -->\s*\n```(\w*)\n([\s\S]*?)\n```/g)) {
    found.push({ at: `${file}:${text.slice(0, m.index).split('\n').length + 1}`, kind: m[1], text: m[2] });
  }
  const marks = text.split('<!-- check -->').length - 1;
  if (marks !== found.length) throw new Error(`${file}: ${marks - found.length} of its <!-- check --> marks have no block after them`);
  return found;
}

// What a client does first with a server it was given.
async function greet(at, cmd, args) {
  if (cmd !== 'nosferatab' || args[0] !== 'mcp') throw new Error(`${at}: this starts ${[cmd, ...args].join(' ')}, not nosferatab mcp`);
  const mcp = new Mcp(browser, folder(), args);
  try {
    await mcp.start();
    const { tools } = await mcp.ask('tools/list', {});
    if (!tools.some((t) => t.name === 'open')) throw new Error(`${at}: the server has no tool "open"`);
  } finally {
    await mcp.stop();
  }
}

async function checkBlock({ at, kind, text }, port) {
  const here = text.replaceAll('localhost:5173', `localhost:${port}`);
  if (kind === 'json') {
    const value = JSON.parse(here);
    if (value.steps) return run(at, here);
    if (!value.mcpServers) throw new Error(`${at}: neither "steps" nor "mcpServers"`);
    for (const { command: cmd, args = [] } of Object.values(value.mcpServers)) await greet(at, cmd, args);
    return;
  }
  if (kind !== 'sh') throw new Error(`${at}: can't check a block of kind "${kind}"`);
  // The commands find the browser as an installed one. `claude` only writes down what it was told.
  const bin = folder();
  const told = path.join(bin, 'told');
  fs.symlinkSync(browser, path.join(bin, 'nosferatab'));
  fs.writeFileSync(path.join(bin, 'claude'), `#!/bin/sh\nprintf '%s\\n' "$@" >> '${told}'\n`, { mode: 0o755 });
  const cwd = folder();
  fs.mkdirSync(path.join(cwd, 'examples'));
  for (const f of runFiles) fs.writeFileSync(path.join(cwd, 'examples', f), fs.readFileSync(path.join(HERE, f), 'utf8').replaceAll('localhost:5173', `localhost:${port}`));
  const { ok, out, err } = await command('bash', ['-euo', 'pipefail', '-c', here], { cwd, env: { PATH: `${bin}:${process.env.PATH}` } });
  if (!ok) throw new Error(`${at}: ${text}\nfailed with:\n${cut(err + out)}`);
  if (!fs.existsSync(told)) return;
  const words = fs.readFileSync(told, 'utf8').trim().split('\n');
  const [cmd, ...args] = words.slice(words.indexOf('--') + 1);
  if (words[0] !== 'mcp' || words[1] !== 'add' || !words.includes('--')) throw new Error(`${at}: claude mcp add NAME -- COMMAND is expected, not claude ${words.join(' ')}`);
  await greet(at, cmd, args);
}

// Node, Python and others start a program in a folder and leave $PWD wrong. `undefined` takes it away.
async function startIn(PWD) {
  const cwd = folder();
  fs.writeFileSync(path.join(cwd, 'page.html'), '<title>Here</title><h1>Here</h1>');
  const { ok, out, err } = await command(browser, ['capture', 'page.html', '--out', 'shots'], { cwd, env: { PWD } });
  if (!ok || !fs.existsSync(path.join(cwd, 'shots/screenshot.png'))) throw new Error(`capture with PWD=${PWD}:\n${cut(err + out)}`);
  const steps = [{ tool: 'open', args: { url: 'page.html' }, expect: 'Here' }, { tool: 'screenshot', args: { path: 'here.png' }, expect: 'saved to' }];
  const ran = await command(browser, ['run', '-'], { cwd, env: { PWD }, input: JSON.stringify({ steps }) });
  if (!ran.ok || !fs.existsSync(path.join(cwd, 'here.png'))) throw new Error(`run with PWD=${PWD}:\n${cut(ran.err + ran.out)}`);
}

async function playwright(url, env) {
  const cli = path.join(HERE, 'playwright/node_modules/@playwright/test/cli.js');
  const { ok, out, err } = await command(process.execPath, [cli, 'test', '--trace', 'off', '--output', folder()], { cwd: path.join(HERE, 'playwright'), env: { APP_URL: url, ...env } });
  if (!ok) throw new Error(`examples/playwright:\n${cut(out)}\n${cut(err)}`);
}

async function install(dir) {
  // Installed already, for exactly this lock file.
  const stamp = path.join(dir, 'node_modules/.package-lock.json');
  if (fs.existsSync(stamp) && fs.statSync(stamp).mtimeMs >= fs.statSync(path.join(dir, 'package-lock.json')).mtimeMs) return;
  const { ok, err } = await command('npm', ['ci', '--ignore-scripts', '--no-audit', '--no-fund'], { cwd: dir, timeout: 300_000 });
  if (!ok) throw new Error(`npm ci in ${dir}:\n${err}`);
}

let failures = 0;
async function check(name, job) {
  if (o.only && !o.only.split(',').some((w) => name.startsWith(w))) return;
  const from = performance.now();
  try {
    await job();
    console.log(`ok      ${name}  ${((performance.now() - from) / 1000).toFixed(1)} s`);
  } catch (e) {
    failures++;
    console.log(`FAILED  ${name}\n${e.message.replace(/^/gm, '    ')}`);
  }
}

let hasRun = false;
try {
  if (!fs.existsSync(browser)) throw new Error(`there is no ${browser}. Build it with tools/build.sh`);
  hasRun = /nosferatab run /.test((await command(browser, ['--help'])).out);
  // Read first, so that a mistake in a mark stops everything at once.
  const marked = DOCS.flatMap(blocks);
  await Promise.all([install(APP), install(path.join(HERE, 'playwright'))]);

  const vite = path.join(APP, 'node_modules/vite/bin/vite.js');
  const dist = folder();
  const [devPort, builtPort, cdpPort] = await Promise.all([freePort(), freePort(), freePort()]);
  const built = await command(process.execPath, [vite, 'build', '--outDir', dist, '--emptyOutDir'], { cwd: APP });
  if (!built.ok) throw new Error(`npm run build:\n${built.err}`);
  const [dev, preview, cdp] = await Promise.all([
    serve(process.execPath, [vite, '--port', devPort, '--strictPort'], `http://localhost:${devPort}`, APP),
    serve(process.execPath, [vite, 'preview', '--port', builtPort, '--strictPort', '--outDir', dist], `http://localhost:${builtPort}`, APP),
    serve(browser, ['serve', '--port', String(cdpPort)], `http://127.0.0.1:${cdpPort}/json/version`, work),
  ]);

  const jobs = [check('started with another PWD', () => startIn('/')), check('started without PWD', () => startIn(undefined))];
  const alone = [];
  for (const file of runFiles) {
    const name = path.basename(file, '.json');
    const text = fs.readFileSync(path.join(HERE, file), 'utf8');
    const job = () => check(name, () => run(`examples/${file}`, text.replaceAll('http://localhost:5173', dev)));
    if (ALONE.includes(name)) alone.push(job);
    else jobs.push(job());
    if (!NEEDS_SOURCE.includes(name)) jobs.push(check(`${name}, built`, () => run(`examples/${file} on the built app`, text.replaceAll('http://localhost:5173', preview))));
  }
  jobs.push(check('playwright, executablePath', () => playwright(dev, { BROWSER: browser })));
  jobs.push(check('playwright, connectOverCDP', () => playwright(dev, { CDP_URL: new URL(cdp).origin })));
  for (const block of marked) {
    if (!hasRun && /^nosferatab run /m.test(block.text)) console.log(`skipped docs ${block.at}: this browser has no "nosferatab run"`);
    else jobs.push(check(`docs ${block.at}`, () => checkBlock(block, devPort)));
  }
  await Promise.all(jobs);
  for (const job of alone) await job();
} catch (e) {
  failures++;
  console.log(`FAILED  ${e.message}`);
} finally {
  for (const child of started) child.kill();
  fs.rmSync(work, { recursive: true, force: true, maxRetries: 5 });
}
process.exitCode = failures ? 1 : 0;
