// Compares two builds of ours: the CI suite's time, processor time and memory, in turn on the same machine, with the order
// swapped every round. Every release is compared with the one before it.
//
//   node harness/perf/loop/versions.mjs OLD NEW [--rounds 10] [--only passing,memory]
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { parseArgs } from 'node:util'
import { median } from './vite.mjs'

const { values: opt, positionals: [old, now] } = parseArgs({ allowPositionals: true, options: { rounds: { type: 'string', default: '10' }, only: { type: 'string', default: 'passing,memory' } } })
if (!now) throw new Error('usage: versions.mjs OLD NEW [--rounds 10] [--only passing,memory]')
const figures = [new Map(), new Map()]

function round(browser) {
  const into = []
  const r = spawnSync('node', [path.join(import.meta.dirname, 'measure.mjs'), '--browser', browser, '--names', 'ours', '--only', opt.only, '--runs', '1'], { encoding: 'utf8' })
  if (r.status !== 0) { console.error(`${browser} failed\n${r.stdout}${r.stderr}`); return null }
  let title = ''
  for (const line of r.stdout.split('\n')) {
    const head = line.match(/^\| (.*?) \| ours \|/), row = line.match(/^\| (.*?) \| ([\d.]+) \|/)
    if (head) title = head[1]
    else if (row) into.push([`${title} | ${row[1]}`, Number(row[2])])
  }
  return into
}
// Stops when a test fails, since such a run's time says nothing. The table then has the rounds before.
for (let i = 0; i < Number(opt.rounds) && !process.exitCode; i++) {
  const both = [null, null]
  for (const k of i % 2 ? [1, 0] : [0, 1]) if (!process.exitCode && !(both[k] = round([old, now][k]))) process.exitCode = 1
  if (process.exitCode) console.error(`stopped in round ${i + 1} of ${opt.rounds}`)
  else for (const k of [0, 1]) for (const [name, x] of both[k]) figures[k].set(name, [...figures[k].get(name) ?? [], x])
}

// A shared machine is twice as slow in one minute as in the next, but the two runs of a round come right after each other.
// So the ratio within a round says more than the medians: here the median of all rounds, and the range that holds the
// true one in 95 of 100 cases, from drawing the rounds again 2,000 times.
let state = 1
const random = () => (state = (state * 48271) % 2147483647) / 2147483647
function ratios(a, b) {
  const all = a.map((x, i) => b[i] / x).filter(Number.isFinite), drawn = []
  if (!all.length) return ['', '']
  for (let i = 0; i < 2000; i++) drawn.push(median(all.map(() => all[Math.floor(random() * all.length)])))
  drawn.sort((x, y) => x - y)
  const share = (x) => `${(x * 100).toFixed(1)}%`
  return [share(median(all)), `${share(drawn[50])} to ${share(drawn[1949])}`]
}
if (!figures[0].size) process.exit()
console.log('| Test | Figure | Old, median | New, median | Old, best | New, best | New / old within a round | Range |\n|---|---|---:|---:|---:|---:|---:|---|')
for (const [name, a] of figures[0]) {
  const b = figures[1].get(name)
  if (!b || !median(a) || a.length !== b.length) continue
  console.log(`| ${name} | ${median(a)} | ${median(b)} | ${Math.min(...a)} | ${Math.min(...b)} | ${ratios(a, b).join(' | ')} |`)
}
