// Measures startup, time to screenshot and peak memory of any browser command next to Chromium.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFile, execFileSync } from 'node:child_process';
import { promisify } from 'node:util';
import { browserArgv, splitCommand } from './exec.mjs';
import { chromiumFlags, fetchChromium, PIN } from './chromium.mjs';
import { CACHE, METER_SOURCE, PLATFORM } from './paths.mjs';

const exec = promisify(execFile);

export function buildMeter() {
  const exe = path.join(CACHE, 'procmeter');
  if (!fs.existsSync(exe) || fs.statSync(exe).mtimeMs < fs.statSync(METER_SOURCE).mtimeMs) {
    fs.mkdirSync(CACHE, { recursive: true });
    execFileSync('cc', ['-O2', '-Wall', '-o', exe, METER_SOURCE], { stdio: 'inherit' });
  }
  return exe;
}

export const quantile = (sorted, q) => {
  const at = (sorted.length - 1) * q, low = Math.floor(at);
  return sorted[low] + (sorted[Math.min(low + 1, sorted.length - 1)] - sorted[low]) * (at - low);
};
const stats = (values) => {
  const s = [...values].sort((a, b) => a - b);
  return { median: quantile(s, 0.5), min: s[0], p90: quantile(s, 0.9), runs: s.length };
};

async function meter(exe, options, argv) {
  const { stdout, stderr } = await exec(exe, [...options, '--', ...argv], { maxBuffer: 1 << 20 });
  const m = JSON.parse(stdout);
  if (m.timedOut) throw new Error(`timed out: ${argv.join(' ')}\n${stderr}`);
  if (m.exitCode !== 0) throw new Error(`exit code ${m.exitCode}: ${argv.join(' ')}\n${stderr}`);
  return m;
}

async function measure({ name, argv, startArgv, ready }, pages, { runs, exe, timeout }) {
  const limit = ['--timeout', String(timeout)];
  const work = fs.mkdtempSync(path.join(os.tmpdir(), 'harness-bench-'));
  let turn = 0;
  const fresh = () => { const dir = path.join(work, String(turn++)); fs.mkdirSync(dir); return dir; };
  const repeat = async (n, once) => {
    await once(); // the first run fills the disk cache and is discarded
    const all = [];
    for (let i = 0; i < n; i++) all.push(await once());
    return all;
  };
  try {
    const result = { name, startup: null, pages: {} };
    if (startArgv) {
      const all = await repeat(runs, () => meter(exe, [...limit, '--ready', ready], startArgv(fresh())));
      if (all.some((m) => m.readyMs === undefined)) throw new Error(`${name} exited without printing "${ready}"`);
      result.startup = stats(all.map((m) => m.readyMs));
    }
    for (const c of pages) {
      const timed = await repeat(runs, () => {
        const dir = fresh();
        return meter(exe, [...limit, '--file', path.join(dir, 'screenshot.png')], argv(c, dir));
      });
      if (timed.some((m) => m.fileMs === undefined)) throw new Error(`${name} wrote no screenshot for ${c.id}`);
      const sampled = [];
      for (let i = 0; i < Math.max(3, Math.ceil(runs / 3)); i++) {
        sampled.push(await meter(exe, [...limit, '--memory'], argv(c, fresh())));
      }
      result.pages[c.id] = {
        screenshotMs: stats(timed.map((m) => m.fileMs)),
        exitMs: stats(timed.map((m) => m.exitMs)),
        peakBytes: stats(sampled.map((m) => m.peakBytes)),
        processes: Math.max(...sampled.map((m) => m.processes)),
        unreadable: Math.max(...sampled.map((m) => m.unreadable)),
      };
    }
    return result;
  } finally { fs.rmSync(work, { recursive: true, force: true, maxRetries: 5 }); }
}

// Headless Chromium driven directly, without the harness's own Node process in the measurement.
async function chromiumSubject() {
  const exe = await fetchChromium('chrome-headless-shell');
  return {
    name: `chrome-headless-shell ${PIN.version}`,
    argv: (c, dir) => [exe, ...chromiumFlags(path.join(dir, 'profile')), `--force-device-scale-factor=${c.dpr}`, `--window-size=${c.width},${c.height}`,
      `--screenshot=${path.join(dir, 'screenshot.png')}`, c.url],
    startArgv: (dir) => [exe, ...chromiumFlags(path.join(dir, 'profile')), '--remote-debugging-port=0'],
    ready: 'DevTools listening on',
  };
}

export async function bench(pages, { command, startCommand, ready, runs, timeout }) {
  const options = { runs, timeout, exe: buildMeter() };
  const subjects = [await chromiumSubject()];
  if (command) {
    subjects.push({
      name: splitCommand(command)[0].split('/').pop(), ready,
      argv: (c, dir) => browserArgv(command, c, dir),
      startArgv: startCommand ? () => splitCommand(startCommand) : null,
    });
  }
  const results = [];
  for (const s of subjects) results.push(await measure(s, pages, options));
  return {
    format: 1, platform: PLATFORM, cpu: os.cpus()[0]?.model, cores: os.cpus().length, runs,
    baseline: results[0], candidate: results[1] ?? null,
  };
}

export function benchTable({ baseline, candidate }) {
  const ms = (s) => (s ? `${s.median.toFixed(1)} ms` : '-');
  const mb = (s) => (s ? `${(s.median / 1048576).toFixed(1)} MB` : '-');
  // A process whose memory the system refused to report makes the total too low, so say so.
  const memory = (p) => (p ? `${mb(p.peakBytes)} in ${p.processes} process${p.processes === 1 ? '' : 'es'}${
    p.unreadable ? ` (${p.unreadable} unreadable)` : ''}` : '-');
  const rows = [['Metric', baseline.name, ...(candidate ? [candidate.name, 'Chromium / candidate'] : [])]];
  const row = (label, a, b, base, cand) => rows.push([label, a,
    ...(candidate ? [b, base && cand ? `${(base.median / cand.median).toFixed(2)}x` : '-'] : [])]);
  const add = (label, format, base, cand) => row(label, format(base), format(cand), base, cand);
  add('startup', ms, baseline.startup, candidate?.startup);
  for (const id in baseline.pages) {
    const b = baseline.pages[id], c = candidate?.pages[id];
    add(`${id}: time to screenshot`, ms, b.screenshotMs, c?.screenshotMs);
    add(`${id}: time to exit`, ms, b.exitMs, c?.exitMs);
    row(`${id}: peak memory`, memory(b), memory(c), b.peakBytes, c?.peakBytes);
  }
  const line = (r) => `| ${r.join(' | ')} |`;
  return [line(rows[0]), line(rows[0].map((_, i) => (i ? '---:' : '---'))), ...rows.slice(1).map(line)].join('\n');
}
