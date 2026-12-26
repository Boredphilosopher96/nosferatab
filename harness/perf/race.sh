#!/usr/bin/env bash
# Our build against Lightpanda and Chromium on a Mac that others use too: short rounds, each with another
# browser first, between two runs of a fixed loop that shows whether the processor kept its clock rate.
# A round counts only when both loops took at most 8% longer than the best loop of all rounds.
#
#   harness/perf/race.sh out/nosferatab [ROUNDS]
set -euo pipefail
own=$(cd "$(dirname "$1")" && pwd)/$(basename "$1") rounds=${2:-3}
cd "$(dirname "$0")"
out=../out/race
rm -rf "$out"
mkdir -p "$out"
orders=(nosferatab,lightpanda,chrome lightpanda,chrome,nosferatab chrome,nosferatab,lightpanda)
# Milliseconds of a loop that fits the first cache. The best of 5, so that only a lasting change shows.
speed() {
  node -e 'let best = 1e9; for (let k = 0; k < 5; k++) { const t = process.hrtime.bigint(); let x = 1; for (let i = 0; i < 6e7; i++) x = Math.imul(x, 31) + i | 0; best = Math.min(best, Number(process.hrtime.bigint() - t) / 1e6); if (x === 42) console.log(x); } console.log(best.toFixed(2))'
}
for ((i = 0; i < rounds; i++)); do
  before=$(speed) load=$(uptime | sed 's/.*averages*: *//')
  node perf.mjs --browsers "${orders[i % 3]}" --browser "$own" --runs "${RUNS:-7}" --only "${ONLY:-ready,screenshot,campfire,crawl,many,cards,steps,update,dom,video}" --out "$out/$i.json" > "$out/$i.txt" 2>&1 || true
  echo "$i ${orders[i % 3]} $before $(speed) load $load | $( (pmset -g batt 2> /dev/null || echo unknown) | head -1)" | tee -a "$out/rounds.txt"
done
node - "$out" <<'JS'
const fs = require('fs'), dir = process.argv[2];
const rounds = fs.readFileSync(`${dir}/rounds.txt`, 'utf8').trim().split('\n').map((l) => l.split(' '));
const best = Math.min(...rounds.flatMap((r) => [+r[2], +r[3]]));
const good = rounds.filter((r) => Math.max(+r[2], +r[3]) <= best * 1.08 && fs.existsSync(`${dir}/${r[0]}.json`)).map((r) => r[0]);
console.log(`rounds that count: ${good.join(' ') || 'none'} of ${rounds.length}, fixed loop at best ${best} ms`);
const all = good.map((i) => JSON.parse(fs.readFileSync(`${dir}/${i}.json`)).browsers);
const names = [...new Set(all.flatMap((b) => Object.keys(b)))], rows = new Map();
for (const b of all) for (const n of names) for (const [s, m] of Object.entries(b[n] ?? {})) for (const [k, v] of Object.entries(m ?? {})) {
  const r = rows.get(`${s} ${k}`) ?? rows.set(`${s} ${k}`, {}).get(`${s} ${k}`);
  (r[n] ??= []).push(v);
}
const middle = (v) => (typeof v[0] === 'number' ? v.sort((a, b) => a - b)[v.length >> 1] : v[0]);
console.log(`| Metric | ${names.join(' | ')} |\n| --- |${' ---: |'.repeat(names.length)}`);
for (const [k, r] of rows) console.log(`| ${k} | ${names.map((n) => (r[n] ? middle(r[n]) : '-')).join(' | ')} |`);
JS
