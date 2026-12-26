#!/usr/bin/env node
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { parseArgs } from 'node:util';
import { bench, benchTable } from '../lib/bench.mjs';
import { loadCases } from '../lib/cases.mjs';
import { fetchChromium, PIN } from '../lib/chromium.mjs';
import { DEFAULT_TOLERANCE } from '../lib/compare.mjs';
import { OUT, refsPlatform } from '../lib/paths.mjs';
import { generate, staleCases } from '../lib/refs.mjs';
import { detail, markdown, resultRow, writeReport } from '../lib/report.mjs';
import { ASPECTS, checkExpectations, passing, runSuite } from '../lib/runner.mjs';

const USAGE = `usage: harness.mjs COMMAND [options]

  fetch                 download the pinned Chromium
  list                  list the cases
  refs                  regenerate this platform's references
  stale                 list cases whose reference is missing or out of date
  run                   compare a browser with the references
  bench                 measure a browser next to Chromium

  --filter A,B          only cases whose id contains A or B
  --out DIR             where results go (default harness/out)

run:
  --browser CMD         browser command (see CONTRACT.md)
  --driver CMD          command for cases with input, dark mode or print (default: drive the browser's executable over CDP)
  --platform NAME       references to compare with (default ${refsPlatform()})
  --require A,B         checks a case must pass: ${ASPECTS.join(', ')} (default all)
  --tolerance-channel N, --tolerance-pixels N, --tolerance-geometry PX
  --expectations FILE   the checks that must pass, per case; only a regression fails the run
  --update-expectations rewrite that file with what passes now
  --record FILE         append the result to a table, with the current commit
  --jobs N, --timeout MS

bench:
  --browser CMD         browser to measure (Chromium alone when left out)
  --start-command CMD   command that starts it and stays running, with --ready TEXT
  --runs N, --timeout MS`;

const text = { type: 'string' };
const { values: o, positionals } = parseArgs({
  allowPositionals: true,
  options: {
    filter: text, out: text, browser: text, driver: text, platform: text, require: text, expectations: text,
    'update-expectations': { type: 'boolean' }, 'tolerance-channel': text, 'tolerance-pixels': text,
    'tolerance-geometry': text, jobs: text, timeout: text, record: text, 'start-command': text, ready: text, runs: text,
    help: { type: 'boolean' },
  },
});

const number = (name, fallback, min = 0) => {
  if (o[name] === undefined) return fallback;
  const n = Number(o[name]);
  if (!Number.isFinite(n) || n < min) throw new Error(`--${name} needs a number of at least ${min}`);
  return n;
};
const cases = (options) => {
  const found = loadCases({ filter: o.filter, ...options });
  if (!found.length) throw new Error('no case matches the filter');
  return found;
};
const out = path.resolve(o.out ?? OUT);
const ciSummary = (md) => { if (process.env.GITHUB_STEP_SUMMARY) fs.appendFileSync(process.env.GITHUB_STEP_SUMMARY, md); };

const REGRESSION_HELP = `
These checks matched Chromium before. Merge the newest main, rebuild, and run on Linux:

  node harness/runner/bin/harness.mjs refs
  node harness/runner/bin/harness.mjs run --browser "$PWD/out/nosferatab" --tolerance-channel 2 \\
    --expectations harness/expected/linux-x64.json

Then open harness/out/index.html. It shows both pictures and the elements that are wrong.
Fix the cause. Taking a check off the list needs a reason in the pull request.
`;

const commands = {
  async fetch() { for (const product in PIN.builds) console.log(await fetchChromium(product)); },
  list() { for (const c of cases()) console.log(c.id); },
  async refs() {
    const dir = await generate(cases(), { all: !o.filter, log: console.log });
    console.log(`references are in ${path.relative(process.cwd(), dir) || dir}`);
  },
  stale() {
    const stale = staleCases(cases(), o.platform ?? refsPlatform());
    for (const [id, why] of stale) console.log(`${id}: ${why}`);
    if (stale.length) process.exitCode = 1;
  },
  async run() {
    if (!o.browser) throw new Error('run needs --browser');
    const require = o.require?.split(',') ?? ASPECTS;
    if (!require.every((a) => ASPECTS.includes(a))) throw new Error(`--require takes ${ASPECTS.join(', ')}`);
    if (o['update-expectations'] && !o.expectations) throw new Error('--update-expectations needs --expectations');
    fs.mkdirSync(out, { recursive: true });
    const report = await runSuite(cases(), {
      command: o.browser, driver: o.driver, platform: o.platform ?? refsPlatform(), out, require,
      jobs: number('jobs', Math.max(1, os.availableParallelism() - 1), 1), timeout: number('timeout', 30000, 1),
      tolerance: {
        channel: number('tolerance-channel', DEFAULT_TOLERANCE.channel),
        pixels: number('tolerance-pixels', DEFAULT_TOLERANCE.pixels),
        geometry: number('tolerance-geometry', DEFAULT_TOLERANCE.geometry),
      },
      log: (r) => console.log(`${r.status.padEnd(7)} ${r.id}${r.status === 'pass' ? '' : `  ${detail(r)}`}`),
    });
    let expectations;
    if (o['update-expectations']) {
      fs.writeFileSync(o.expectations, `${JSON.stringify(passing(report), null, 1)}\n`);
    }
    if (o.expectations) expectations = checkExpectations(report, JSON.parse(fs.readFileSync(o.expectations, 'utf8')));
    writeReport(report, out, expectations);
    if (o.record) {
      const commit = execFileSync('git', ['rev-parse', '--short=7', 'HEAD'], { encoding: 'utf8' }).trim();
      fs.appendFileSync(o.record, resultRow(report, commit, new Date().toISOString().slice(0, 16).replace('T', ' ')));
    }
    ciSummary(markdown(report, expectations));
    const s = report.summary;
    console.log(`\n${s.passed}/${s.total} cases match: ${ASPECTS.map((a) => `${a} ${s[a].passed}`).join(', ')}, errors ${s.errors}\nstyles compare ${Math.round(s.coverage * 100)}% of Chromium's computed properties`);
    if (report.honesty) console.log(`wrong without a reported gap: ${report.honesty.unreported.length} (${report.honesty.unreported.join(', ')})`);
    if (expectations?.regressions.length) console.log(`regressions: ${expectations.regressions.join(', ')}\n${REGRESSION_HELP}`);
    console.log(`report: ${path.join(out, 'index.html')}`);
    if (expectations ? expectations.regressions.length : s.passed < s.total) process.exitCode = 1;
  },
  async bench() {
    if (!!o['start-command'] !== !!o.ready) throw new Error('--start-command and --ready go together');
    const result = await bench(cases({ filter: o.filter ?? '00-bench/', bench: true }), {
      command: o.browser, startCommand: o['start-command'], ready: o.ready,
      runs: number('runs', 15, 1), timeout: number('timeout', 30000, 1),
    });
    fs.mkdirSync(out, { recursive: true });
    fs.writeFileSync(path.join(out, 'bench.json'), `${JSON.stringify(result, null, 1)}\n`);
    const table = benchTable(result);
    console.log(table);
    ciSummary(`### Benchmark on ${result.platform} (${result.cpu}, median of ${result.runs})\n\n${table}\n`);
  },
};

const command = commands[positionals[0]];
if (o.help || !command || positionals.length > 1) {
  console.log(USAGE);
  process.exit(o.help ? 0 : 2);
}
try { await command(); } catch (e) { console.error(`error: ${e.message}`); process.exit(2); }
