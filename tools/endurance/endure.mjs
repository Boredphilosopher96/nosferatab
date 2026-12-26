#!/usr/bin/env node
// Does memory come back? Runs each scenario of scenarios.mjs in a browser of its own, round after
// round, and samples the process whenever it has been quiet, since collection waits for that.
//
//   node tools/endurance/endure.mjs --browser out/nosferatab [--seconds 1.6] [--rounds N] [--only TEXT]
//     [--limit 1.5] [--json]
//
// The first quarter of the rounds only warms up. --rounds is for all of them and replaces --seconds, the time
// for each scenario. Exit code: 0 when nothing grew, 1 when something did or failed, 2 for bad arguments.
// A scenario grew when RSS rose by more than --limit kB a round, and was still rising in the second half, by more
// than 1.5 MB. Caches fill up in the first. Threads and files that rise count too.
import { parseArgs } from 'node:util';
import { serve, mcp, host, sample, sleep } from './browser.mjs';
import { files, scenarios, mcpScenarios } from './scenarios.mjs';

let o;
try {
  o = parseArgs({ options: { browser: { type: 'string' }, seconds: { type: 'string', default: '1.6' }, rounds: { type: 'string' }, only: { type: 'string', default: '' }, limit: { type: 'string', default: '1.5' }, json: { type: 'boolean' } } }).values;
  if (!o.browser) throw new Error('--browser is missing');
} catch (e) { console.error(e.message); process.exit(2); }

const SAMPLES = 7;
const NOISE = 1536;

/** The lowest of a few readings after the browser had time to collect. */
async function rest(pid) {
  await sleep(180);
  let low = sample(pid);
  for (let i = 0; i < 3; i++) { await sleep(25); const s = sample(pid); if (s.rss < low.rss) low = s; }
  return low;
}

/** The median of the slopes between all pairs, which one odd sample can't move. */
function slope(samples, key) {
  const all = [];
  for (let i = 0; i < samples.length; i++) for (let k = i + 1; k < samples.length; k++) all.push((samples[k][key] - samples[i][key]) / (samples[k].at - samples[i].at));
  return all.sort((a, b) => a - b)[all.length >> 1];
}

/** A round that never ends must not stop the run. */
async function timed(work) {
  let t;
  const late = new Promise((_, no) => { t = setTimeout(() => no(new Error('a round took over 20 s')), 20000); });
  try { return await Promise.race([work, late]); } finally { clearTimeout(t); }
}

async function measure(open, make, url) {
  const b = await open(o.browser);
  try {
    const round = await timed(make(b, url));
    let at = 0;
    const until = Date.now() + o.seconds * 250;
    while (o.rounds ? at < o.rounds / 4 : Date.now() < until || at < 8) await timed(round(at++));
    const step = Math.max(1, Math.round((o.rounds ? o.rounds - at : at * 3) / (SAMPLES - 1)));
    const samples = [{ at, ...await rest(b.pid) }];
    while (samples.length < SAMPLES) {
      for (let i = 0; i < step; i++) await timed(round(at++));
      samples.push({ at, ...await rest(b.pid) });
    }
    const [first, last] = [samples[0], samples.at(-1)];
    const r = { rounds: at, perRound: slope(samples, 'rss'), dataPerRound: slope(samples, 'data'), rss: samples.map(s => s.rss), threads: last.threads - first.threads, files: last.files - first.files };
    // A pool of threads or of connections to a server fills up, and then stays.
    const more = key => Math.min(slope(samples, key), last[key] - samples[SAMPLES >> 1][key]) > 0;
    r.grew = r.perRound > +o.limit && last.rss - samples[SAMPLES >> 1].rss > NOISE || more('threads') || more('files');
    return r;
  } finally { await b.close(); }
}

const server = await host(files);
let bad = 0;
const results = {};
if (!o.json) console.log('  kB/round  data/round  rounds  RSS in MB, first to last');
for (const [open, set] of [[serve, scenarios], [mcp, mcpScenarios]]) {
  for (const [name, make] of Object.entries(set)) {
    if (!name.includes(o.only)) continue;
    let r;
    try { r = await measure(open, make, server.url); } catch (e) { r = { failed: e.message }; }
    results[name] = r;
    if (r.failed || r.grew) bad++;
    if (o.json) continue;
    if (r.failed) { console.log(`FAILED ${name}: ${r.failed}`); continue; }
    const more = (r.threads ? `, ${r.threads} threads` : '') + (r.files ? `, ${r.files} files` : '');
    console.log(`${r.grew ? '!' : ' '} ${r.perRound.toFixed(2).padStart(8)}  ${r.dataPerRound.toFixed(2).padStart(10)}  ${String(r.rounds).padStart(6)}  ${name}: ${r.rss.map(k => (k / 1024).toFixed(1)).join(' ')}${more}`);
  }
}
server.close();
if (o.json) console.log(JSON.stringify(results, null, 1));
else console.log(bad ? `${bad} of ${Object.keys(results).length} grew or failed` : 'nothing grew');
process.exit(bad ? 1 : 0);
