#!/usr/bin/env node
// The web platform tests in Nosferatab and in Chromium. See ../README.md.
import { createHash } from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { parseArgs } from 'node:util';
import { HARNESS } from '../../runner/lib/paths.mjs';
import { HERE, ROOT, Server, fetchTests, listTests } from '../lib/wpt.mjs';
import { Runner, withoutPorts } from '../lib/run.mjs';
import { FIRST, compareRuns, markdown, passes } from '../lib/table.mjs';

const USAGE = `usage: wpt.mjs <command> [directory or test URL ...]

  fetch                 download the tests
  run --browser EXE     run tests in Nosferatab
  run --chromium        run tests in the pinned Chromium
  table                 compare the last two runs, area by area
  failures              list what Chromium passes and Nosferatab doesn't
  check --browser EXE   run the tests of expected.json; fails when one that must pass doesn't
  expect                add what now passes to expected.json, from the last runs

  --jobs N              how many tests at once (default: twice the processor's cores)
  --seconds N           time limit of an ordinary test (default 5, then 11 for what was stopped; 11 for Chromium)
  --memory N            most MB that a test may use (default 1024)
  --out DIR             where results go (default harness/out/wpt)
  --match TEXT          only tests whose URL contains the text
  --every N             check: only every Nth test file, always the same ones
  --type TYPE           only testharness, reftest or crashtest
  --https               also run the tests that need a secure page, from http://localhost
  --tls                 the same over HTTPS from the tests' own host, and also those inside of service workers;
                        check and expect then use expected-tls.json
  --verbose             print each failure

Without directories: ${FIRST.join(', ')}.`;

const { values: opt, positionals } = parseArgs({ allowPositionals: true, options: {
  browser: { type: 'string' }, chromium: { type: 'boolean' }, jobs: { type: 'string' }, seconds: { type: 'string' },
  memory: { type: 'string', default: '1024' }, out: { type: 'string', default: path.join(HARNESS, 'out', 'wpt') },
  match: { type: 'string' }, every: { type: 'string', default: '1' }, type: { type: 'string' }, verbose: { type: 'boolean' }, https: { type: 'boolean' }, tls: { type: 'boolean' }, help: { type: 'boolean' } } });
const [command, ...places] = positionals;
const dirs = (places.length ? places : FIRST).map((d) => d.replace(/^\/|\/$/g, ''));
const SLOW = 1000;
// Needs a font with Japanese glyphs, which GitHub's machines don't have: there it compares empty boxes.
const NEEDS_FONTS = ['/html/semantics/text-level-semantics/the-ruby-element/ruby-usage.html'];
// Left out of the check: it expects the messages of two frames in one order, which a busy machine changes.
const LEFT_OUT = ['/webmessaging/with-ports/021.html'];
const EXPECTED = path.join(HERE, opt.tls ? 'expected-tls.json' : 'expected.json');
const file = (name) => path.join(opt.out, `${name}.json`);
const load = (name) => (fs.existsSync(file(name)) ? JSON.parse(withoutPorts(fs.readFileSync(file(name), 'utf8'))) : {});
const inPlaces = (url) => !places.length || dirs.some((d) => url === `/${d}` || url.startsWith(`/${d}/`));

async function run(tests, name) {
  if (!name.startsWith('chromium') && !opt.browser) throw new Error('--browser EXE is missing');
  const reference = name === 'chromium';
  const seconds = Number(opt.seconds ?? (reference ? 11 : 5));
  const server = await Server.start(opt.tls);
  const results = {}, start = Date.now();
  let count = 0, said = 0, stopped = 0;
  try {
    const runner = new Runner({ exe: reference ? null : path.resolve(opt.browser), origin: server.origin, secure: server.secure, seconds, long: reference ? 3 : 12,
      jobs: Number(opt.jobs ?? os.availableParallelism() * 2), memory: Number(opt.memory) });
    await runner.all(tests, (test, result) => {
      results[test.url] = result;
      if (opt.verbose) {
        const bad = Object.entries(result.tests ?? {}).filter(([, s]) => s !== 'PASS');
        if (bad.length || !['OK', 'PASS'].includes(result.status)) {
          console.log(`${result.status} ${test.url} ${result.message ?? ''}`);
          for (const [k, s] of bad) console.log(`  ${s} ${k}: ${result.why?.[k] ?? ''}`);
        }
      }
      // Named at once, because a run that is cut short never gets to its list.
      else if (command === 'check' && !['OK', 'PASS', 'FAIL'].includes(result.status) && ++stopped <= 20) console.error(`${result.status} ${test.url} after ${(result.ms / 1000).toFixed(1)} s: ${result.message ?? ''}`);
      if (++count % 25 === 0 && Date.now() - said > 10_000) { said = Date.now(); console.error(`${count} of ${tests.length}, ${Math.round((said - start) / 1000)} s`); }
    });
  } finally { server.stop(); }
  console.error(`${count} tests in ${Math.round((Date.now() - start) / 1000)} s`);
  return results;
}

const pick = (tests) => tests.filter((t) => (!opt.match || t.url.includes(opt.match)) && (!opt.type || t.type === opt.type));

if (opt.help || !command) console.log(USAGE);
else if (command === 'fetch') { fetchTests(); console.log(ROOT); }
else if (command === 'run') {
  fetchTests();
  const name = opt.chromium ? 'chromium' : 'nosferatab';
  // Only what Chromium passes counts, so the rest need not run when that is known.
  const theirs = opt.chromium ? {} : load('chromium');
  const tests = pick(listTests(dirs, opt.https, opt.tls)).filter((t) => !theirs[t.url] || passes(theirs[t.url]).length);
  const results = await run(tests, name);
  // Most of what is stopped would hang for ever. The rest gets the time that Chromium had.
  const stopped = tests.filter((t) => results[t.url]?.status === 'TIMEOUT' && theirs[t.url] && theirs[t.url].status !== 'TIMEOUT');
  if (!opt.seconds && stopped.length) {
    opt.seconds = '11';
    Object.assign(results, await run(stopped, name));
  }
  fs.mkdirSync(opt.out, { recursive: true });
  fs.writeFileSync(file(name), JSON.stringify({ ...load(name), ...results }));
} else if (command === 'table' || command === 'failures') {
  const { rows, missing } = compareRuns(load('chromium'), load('nosferatab'), dirs);
  if (command === 'table') console.log(markdown(rows));
  else for (const m of missing.filter((x) => inPlaces(x.url) && (!opt.match || x.url.includes(opt.match)))) {
    console.log(`${m.status} ${m.url} ${m.lost.length} of ${m.of} ${m.message ?? ''}`);
    if (opt.verbose) for (const [k, s, why] of m.lost) if (k) console.log(`  ${s} ${k}: ${why}`);
  }
} else if (command === 'check') {
  // expected.json holds how many checks of each file must pass.
  fetchTests();
  const expected = JSON.parse(fs.readFileSync(EXPECTED, 'utf8'));
  const areas = [...new Set(Object.keys(expected).map((url) => url.split('/')[1]))];
  // Neighbours test much the same thing, so a fixed share spread by address still notices most of what breaks.
  const isChosen = (url) => createHash('sha1').update(url).digest().readUInt32BE() % Number(opt.every) === 0;
  let tests = pick(listTests(areas, true, opt.tls)).filter((t) => t.url in expected && inPlaces(t.url) && isChosen(t.url));
  const asked = tests.length;
  const enough = (t, r) => passes(r).length >= expected[t.url];
  let bad = [], results = {};
  // A busy machine can stop a test that passes, so what fails runs again, with fewer at once.
  for (const jobs of [undefined, 4, 1]) {
    if (jobs) opt.jobs = String(jobs);
    results = await run(tests, 'nosferatab');
    bad = tests.filter((t) => !enough(t, results[t.url]));
    if (!bad.length || (jobs === undefined && bad.length > 300)) break;
    tests = bad;
  }
  console.log(`${bad.length ? 'regressions' : 'no regressions'}: ${bad.length} of ${asked} test files`);
  for (const t of bad) {
    const r = results[t.url], lost = Object.entries(r.tests ?? {}).filter(([, s]) => s !== 'PASS');
    console.log(`  ${t.url}: ${passes(r).length} of ${expected[t.url]} checks pass, ${r.status} ${r.message ?? ''}`);
    for (const [k, s] of lost.slice(0, 5)) console.log(`    ${s} ${k}: ${r.why?.[k] ?? ''}`);
  }
  process.exitCode = bad.length ? 1 : 0;
} else if (command === 'expect') {
  const theirs = load('chromium'), ours = load('nosferatab');
  const expected = fs.existsSync(EXPECTED) ? JSON.parse(fs.readFileSync(EXPECTED, 'utf8')) : {};
  for (const [url, r] of Object.entries(ours)) {
    const both = new Set(passes(theirs[url]));
    const n = passes(r).filter((k) => both.has(k)).length;
    // A test that was stopped passes some checks only when the machine is fast enough.
    // One that takes seconds holds up everyone who waits for the check.
    if (n && !NEEDS_FONTS.includes(url) && !LEFT_OUT.includes(url) && ['OK', 'PASS'].includes(r.status) && r.ms < SLOW) expected[url] = Math.max(n, expected[url] ?? 0);
  }
  const lines = Object.keys(expected).sort().map((k) => `${JSON.stringify(k)}: ${expected[k]}`);
  fs.writeFileSync(EXPECTED, `{\n${lines.join(',\n')}\n}\n`);
  console.log(`${lines.length} test files, ${Object.values(expected).reduce((a, b) => a + b, 0)} checks`);
} else { console.error(USAGE); process.exitCode = 2; }
process.exitCode ??= 0;
