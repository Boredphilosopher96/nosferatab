import { spawn } from 'node:child_process';
import path from 'node:path';
import { HARNESS } from './paths.mjs';

const DRIVER = path.join(HARNESS, 'runner', 'bin', 'drive.mjs');

// Splits a command string into words, honouring quotes. No shell is involved.
export function splitCommand(text) {
  const words = [];
  let word = null, quote = null;
  for (let i = 0; i < text.length; i++) {
    const c = text[i];
    if (quote) {
      if (c === quote) quote = null;
      else if (c === '\\' && quote === '"' && /["\\]/.test(text[i + 1] ?? '')) word += text[++i];
      else word += c;
    } else if (c === '"' || c === "'") { quote = c; word ??= ''; }
    else if (/\s/.test(c)) { if (word !== null) words.push(word); word = null; }
    else if (c === '\\' && i + 1 < text.length) word = (word ?? '') + text[++i];
    else word = (word ?? '') + c;
  }
  if (quote) throw new Error(`unclosed quote in command: ${text}`);
  if (word !== null) words.push(word);
  if (!words.length) throw new Error('empty browser command');
  return words;
}

// A command that names no placeholder follows CONTRACT.md. One that does is filled in as written.
export function browserArgv(command, { url, width, height, dpr }, out) {
  const values = { url, width, height, dpr, out, screenshot: `${out}/screenshot.png` };
  const words = splitCommand(command);
  if (!words.some((w) => /\{(url|out|screenshot)\}/.test(w))) {
    return [...words, 'capture', url, '--viewport', `${width}x${height}`, '--dpr', String(dpr), '--wait', 'load', '--out', out];
  }
  return words.map((w) => w.replace(/\{(\w+)\}/g, (all, k) => (k in values ? values[k] : all)));
}

// The command for a case that needs a driver. By default it drives the browser that `command` names.
export function driverArgv(driver, command, c, out) {
  const words = driver ? splitCommand(driver) : [process.execPath, DRIVER, splitCommand(command)[0]];
  return [...words, c.id, '--out', out];
}

// Runs a command in its own process group, so that a timeout stops the browser's children as well.
export function run(argv, { timeout }) {
  return new Promise((resolve) => {
    const start = performance.now();
    let log = '', timedOut = false;
    const child = spawn(argv[0], argv.slice(1), { stdio: ['ignore', 'pipe', 'pipe'], detached: true });
    const append = (d) => { log = (log + d).slice(-4000); };
    child.stdout.on('data', append);
    child.stderr.on('data', append);
    const killGroup = () => { try { process.kill(-child.pid, 'SIGKILL'); } catch { /* already gone */ } };
    const timer = setTimeout(() => { timedOut = true; killGroup(); }, timeout);
    const finish = (code, error) => {
      clearTimeout(timer);
      resolve({ code, error, timedOut, log: log.trim(), ms });
    };
    let ms = 0;
    child.on('error', (e) => finish(null, e.message));
    child.on('exit', (code, signal) => {
      ms = Math.round(performance.now() - start);
      const error = code === null && !timedOut ? `killed by ${signal}` : null;
      killGroup();
      // The last output can arrive after the exit. Don't wait long: an escaped child may hold the pipe open.
      const late = setTimeout(() => finish(code, error), 500);
      child.on('close', () => { clearTimeout(late); finish(code, error); });
    });
  });
}

export async function pool(items, jobs, fn) {
  const results = new Array(items.length);
  let next = 0;
  await Promise.all(Array.from({ length: Math.min(jobs, items.length) }, async () => {
    while (next < items.length) { const i = next++; results[i] = await fn(items[i], i); }
  }));
  return results;
}
