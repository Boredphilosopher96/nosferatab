#!/usr/bin/env node
// Counts the instructions of `nosferatab capture` for two builds, which repeats within 0.1% even on
// shared machines where times don't. Linux only, needs valgrind.
//   cost.mjs --base OLD --head NEW [--max-growth PERCENT]
// Without --max-growth it only reports. With it, a larger growth gives exit code 1.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { parseArgs } from 'node:util';
import '../runner/lib/paths.mjs';

const { values: o } = parseArgs({ options: { base: { type: 'string' }, head: { type: 'string' }, 'max-growth': { type: 'string' } } });
if (!o.base || !o.head) { console.error('usage: cost.mjs --base OLD --head NEW [--max-growth PERCENT]'); process.exit(2); }

const rows = (n) => `<!doctype html><title>Rows</title><style>
${Array.from({ length: 100 }, (_, i) => `.c${i} { color: rgb(${i}, 0, 0); padding: ${i % 7}px; border: 1px solid #ccc }`).join('\n')}
</style><body>${Array.from({ length: n / 4 }, (_, i) => `<div class="c${i % 100} row"><p>Item ${i} <b>bold</b> and <i>text</i></p></div>`).join('\n')}`;
const nested = (depth) => `<!doctype html><title>Nested</title><style>div { padding: 1px; border-left: 1px solid #aaa }</style><body>${
  Array.from({ length: 20 }, () => `${'<div>'.repeat(depth)}deep${'</div>'.repeat(depth)}`).join('')}`;
const PAGES = { blank: '<!doctype html><title>Blank</title><body>', 'rows-1000': rows(1000), 'rows-20000': rows(20000), 'nested-50': nested(50) };

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'nt-cost-'));
function count(exe, page) {
  fs.rmSync(path.join(work, 'out'), { recursive: true, force: true });
  const r = spawnSync('valgrind', ['--tool=cachegrind', '--cache-sim=no', '--cachegrind-out-file=/dev/null', path.resolve(exe), 'capture',
    `file://${path.join(work, `${page}.html`)}`, '--viewport', '1280x720', '--dpr', '1', '--out', path.join(work, 'out')], { encoding: 'utf8' });
  const n = r.stderr?.match(/I\s+refs:\s+([\d,]+)/);
  if (r.status !== 0 || !n || !fs.existsSync(path.join(work, 'out', 'screenshot.png'))) return null; // this build can't show the page
  return Number(n[1].replaceAll(',', ''));
}

const lines = ['| Page | Before | After | Change |', '| --- | ---: | ---: | ---: |'];
const limit = o['max-growth'] === undefined ? Infinity : Number(o['max-growth']);
if (Number.isNaN(limit)) { console.error('--max-growth needs a number'); process.exit(2); }
const millions = (n) => (n === null ? 'failed' : `${(n / 1e6).toFixed(1)} M`);
let bad = false;
try {
  for (const [page, html] of Object.entries(PAGES)) fs.writeFileSync(path.join(work, `${page}.html`), html);
  for (const page of Object.keys(PAGES)) {
    const base = count(o.base, page), head = count(o.head, page);
    const growth = base && head ? (head / base - 1) * 100 : null;
    if (head === null || growth > limit) bad = true;
    lines.push(`| ${page} | ${millions(base)} | ${millions(head)} | ${growth === null ? '-' : `${growth >= 0 ? '+' : ''}${growth.toFixed(1)}%`} |`);
  }
} finally { fs.rmSync(work, { recursive: true, force: true }); }
const table = `### Instructions of one capture\n\n${lines.join('\n')}\n`;
console.log(table);
if (process.env.GITHUB_STEP_SUMMARY) fs.appendFileSync(process.env.GITHUB_STEP_SUMMARY, table);
if (bad) { console.error('a page failed or costs too much more than before'); process.exit(1); }
