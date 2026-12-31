// Times what people and agents do with Playwright, in Chromium and in ours. The README says what it means.
//
//   node harness/perf/loop/measure.mjs --browser out/nosferatab [--only regression,plain,passing,ci,memory,dev,recordings,compare] [--runs 3] [--json FILE]
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import https from 'node:https'
import { spawn, spawnSync } from 'node:child_process'
import { parseArgs } from 'node:util'
import { listen, median } from './vite.mjs'
import { fetchLightpanda } from '../browsers.mjs'
import { fetchChromium } from '../../runner/lib/chromium.mjs'

const HERE = import.meta.dirname
const { values: opt } = parseArgs({ options: { browser: { type: 'string' }, only: { type: 'string', default: 'regression,plain,passing,ci,memory,dev,recordings,compare' }, runs: { type: 'string', default: '3' }, json: { type: 'string' }, names: { type: 'string', default: 'chromium,ours' } } })
const RUNS = Number(opt.runs), WORK = fs.mkdtempSync(path.join(os.tmpdir(), 'loop-'))
// Node then reads macOS's certificates on a thread that a short process waits for at its end.
delete process.env.NODE_USE_SYSTEM_CA
// Our browser keeps its data here instead of in the home folder of whoever runs this.
// Scripts that `nosferatab compile` has kept are only in the folder that it was given.
process.env.NOSFERATAB_HOME ??= fs.mkdtempSync(path.join(WORK, 'home-'))
const only = new Set(opt.only.split(','))
const browsers = Object.fromEntries(await Promise.all(opt.names.split(',').map(async (n) => [n, fs.realpathSync(n === 'ours' ? opt.browser : n === 'lightpanda' ? fetchLightpanda() : await fetchChromium('chrome-headless-shell'))])))

function prepare() {
  const run = (cmd, args, env) => { const r = spawnSync(cmd, args, { cwd: HERE, encoding: 'utf8', env: { ...process.env, ...env } }); if (r.status !== 0) throw new Error(`${cmd} ${args.join(' ')}\n${r.stdout}${r.stderr}`) }
  const wanted = JSON.parse(fs.readFileSync(path.join(HERE, 'package.json'), 'utf8')).dependencies['@playwright/test'], there = path.join(HERE, 'node_modules/@playwright/test/package.json')
  if (!fs.existsSync(there) || JSON.parse(fs.readFileSync(there, 'utf8')).version !== wanted) run('npm', ['ci', '--no-audit', '--no-fund'])
  if (!process.env.PLAYWRIGHT_BROWSERS_PATH) {
    process.env.PLAYWRIGHT_BROWSERS_PATH = path.join(HERE, '../../.cache/playwright')
    run('npx', ['playwright', 'install', 'ffmpeg'])
  }
  for (const r of ['a', 'b']) run('npx', ['vite', 'build', 'app', '--outDir', `dist-${r}`], { VITE_RELEASE: r })
  run('cc', ['-O2', '-Wall', '-o', path.join(WORK, 'who'), 'who.c'])
}

async function deploy(release, port, delay = 10) {
  const p = spawn('node', ['server.mjs', port, `app/dist-${release}`, delay], { cwd: HERE, stdio: ['ignore', 'pipe', 'inherit'] })
  await new Promise((r) => { p.stdout.once('data', r) })
  return { url: `https://127.0.0.1:${port}`, stop: () => p.kill() }
}
const get = (url) => new Promise((resolve, reject) => { https.get(url, { rejectUnauthorized: false }, (r) => { const d = []; r.on('data', (x) => d.push(x)).on('end', () => resolve(JSON.parse(Buffer.concat(d)))) }).on('error', reject) })

// How long Vite takes to tell of a change, whatever the browser.
async function notices(env) {
  const folder = path.join(HERE, 'out', 'dev'), at = path.join(folder, 'src', 'style.css'), css = fs.readFileSync(at)
  const vite = spawn('node', ['node_modules/vite/bin/vite.js', folder, '--port', '4504'], { cwd: HERE, stdio: ['ignore', 'pipe', 'inherit'], env: { ...process.env, ...env } })
  await new Promise((r) => { vite.stdout.on('data', (d) => /4504/.test(d) && r()) })
  const url = 'http://127.0.0.1:4504'
  for (const p of ['/@vite/client', '/src/main.jsx', '/src/style.css']) await (await fetch(url + p, { headers: { 'Sec-Fetch-Dest': 'script' } })).text()
  const line = await listen(url), took = []
  for (let i = 0; i < 15; i++) {
    await new Promise((r) => { setTimeout(r, 200) })
    const from = performance.now()
    fs.writeFileSync(at, `${css}\n/* ${i} */\n`)
    took.push(await line.next() - from)
  }
  line.close()
  vite.kill()
  await new Promise((r) => { vite.on('exit', r) })
  return median(took)
}
// One `playwright test`, as from a shell.
async function suite(name, site, { args = [], env = {}, watch = 0, memory = false } = {}) {
  const out = path.join(WORK, name), notes = path.join(WORK, 'notes')
  for (const d of [notes, path.join(out, 'results')]) fs.rmSync(d, { recursive: true, force: true })
  fs.mkdirSync(notes)
  const from = performance.timeOrigin + performance.now()
  const p = spawn('node', ['node_modules/@playwright/test/cli.js', 'test', ...args], { cwd: HERE, stdio: ['ignore', 'pipe', 'inherit'], env: {
    ...process.env, BROWSER: browsers[name], BASE_URL: site.url, OUT: out, FORCE_COLOR: '0', ...(watch && { LOOP_WATCH: notes }),
    NODE_OPTIONS: `${process.env.NODE_OPTIONS ?? ''} --require ${HERE}/watch.cjs`, ...env,
  } })
  let log = ''
  p.stdout.on('data', (d) => { log += d })
  const eye = watch || memory ? spawn(path.join(WORK, 'who'), [p.pid, browsers[name], memory ? 100 : watch, ...(memory ? ['memory'] : [])], { stdio: ['pipe', 'pipe', 'inherit'] }) : null
  let seen = ''
  eye?.stdout.on('data', (d) => { seen += d })
  await new Promise((r) => { p.on('exit', r) })
  const to = performance.timeOrigin + performance.now()
  if (eye) { eye.stdin.end(); await new Promise((r) => { eye.stdout.on('end', r) }) }
  const report = JSON.parse(fs.readFileSync(path.join(out, 'report.json'), 'utf8'))
  const specs = []
  const walk = (s) => { for (const x of s.specs ?? []) specs.push(x); (s.suites ?? []).forEach(walk) }
  report.suites.forEach(walk)
  const failed = specs.filter((s) => !s.ok).map((s) => s.title)
  const tries = specs.flatMap((s) => s.tests.flatMap((t) => t.results.map((r) => ({ ...r, title: s.title })))).filter((r) => r.workerIndex >= 0).map((r) => ({ title: r.title, lane: r.parallelIndex, worker: r.workerIndex, from: Date.parse(r.startTime), to: Date.parse(r.startTime) + r.duration }))
  return { from, to, ms: to - from, out, log, tries, failed, passed: report.stats.expected, eye: seen && JSON.parse(seen), notes: fs.readdirSync(notes).map((f) => JSON.parse(fs.readFileSync(path.join(notes, f), 'utf8'))) }
}

// The time of a suite whose tests fail says nothing.
function check(name, r) {
  if (!r.failed.length && r.passed) return
  console.error(`${name}: ${r.failed.length} tests failed: ${r.failed.join(', ')}\n${r.log.match(/^ +(\w*Error:.*)$/m)?.[1] ?? ''}`)
  process.exitCode = 1
}

// Where the time of a run with several workers goes: what the worker that is ready last does, one after the other. Only
// that decides how long the run takes, however busy the others are.
function lastLane(r) {
  const first = r.tries.toSorted((a, b) => a.from - b.from), end = Math.max(...first.map((t) => t.to))
  const lane = first.filter((t) => t.lane === first.find((x) => x.to === end).lane)
  const ms = { tests: 0, between: 0, starts: 0 }
  for (const [i, t] of lane.entries()) {
    ms.tests += t.to - t.from
    if (i) ms[t.worker === lane[i - 1].worker ? 'between' : 'starts'] += t.from - lane[i - 1].to
  }
  return { 'until the first test, ms': first[0].from - r.from, 'last lane until its first test, ms': lane[0].from - first[0].from, 'last lane in tests, ms': ms.tests, 'last lane between tests, ms': ms.between, 'last lane, new workers, ms': ms.starts, 'after the last test, ms': r.to - end }
}

function printLanes(name, r) {
  console.log(`\n${name}, last run, ms after its start (| is a new worker):`)
  const seen = new Map()
  for (const t of r.tries.toSorted((a, b) => a.from - b.from)) {
    if (!seen.has(t.lane)) seen.set(t.lane, { text: '' })
    const l = seen.get(t.lane)
    l.text += `${l.worker === t.worker ? '' : ' |'} ${Math.round(t.from - r.from)}-${Math.round(t.to - r.from)} ${t.title},`
    l.worker = t.worker
  }
  for (const l of seen.values()) console.log(`-${l.text}`)
  console.log(`- end ${Math.round(r.ms)}`)
}

// Joins intervals into ones that don't meet.
function union(list) {
  const all = []
  for (const [a, b] of list.toSorted((x, y) => x[0] - y[0])) if (all.length && a <= all.at(-1)[1]) all.at(-1)[1] = Math.max(all.at(-1)[1], b); else all.push([a, b])
  return all
}
function overlap(x, y) {
  let ms = 0
  for (let i = 0, j = 0; i < x.length && j < y.length;) { ms += Math.max(0, Math.min(x[i][1], y[j][1]) - Math.max(x[i][0], y[j][0])); if (x[i][1] < y[j][1]) i++; else j++ }
  return ms
}
const length = (list) => list.reduce((s, [a, b]) => s + b - a, 0)

// Splits the time of a run with one worker: whoever the worker waits for has the time. Where the browser works
// while an answer of the server is under way, the time is the browser's, since it would work anyway.
function split(run, timeline, period) {
  const workers = run.notes.filter((n) => n.browsers.length)
  const waits = union(workers.flatMap((n) => n.waits.map(([at, ms]) => [at - ms, at])))
  const busy = union(run.eye.busy.map((t) => [t - period / 2, t + period / 2 + 0.2]))
  const network = union(timeline)
  const inBrowser = overlap(waits, busy)
  const both = overlap(union([...busy, ...network]), waits)
  const total = length(waits)
  return { node: run.ms - total, browser: inBrowser, network: both - inBrowser, nobody: total - both }
}
const middle = (rows) => Object.fromEntries(Object.keys(rows[0]).map((k) => [k, median(rows.map((r) => r[k]))]))
const table = (title, rows) => {
  const keys = [...new Set(Object.values(rows).flatMap(Object.keys))]
  console.log(`\n| ${title} | ${Object.keys(rows).join(' | ')} |\n|---|${'---:|'.repeat(Object.keys(rows).length)}`)
  for (const k of keys) console.log(`| ${k} | ${Object.values(rows).map((r) => (typeof r[k] === 'number' ? Math.round(r[k]) : r[k] ?? '-')).join(' | ')} |`)
}

const results = {}
// Playwright can't start Lightpanda, only connect to it, so it has no suite.
const suites = Object.keys(browsers).filter((n) => n !== 'lightpanda')
const each = async (what, names = suites) => { const rows = {}; for (const name of names) rows[name] = await what(name); return rows }
const PERIOD = 4

prepare()
const [before, after] = [await deploy('a', 4501), await deploy('b', 4502)]
try {
  // Pictures of the version before, by the same browser. The run after it finds what changed.
  if (only.has('regression')) {
    results.changed = await each(async (name) => {
      await suite(name, before, { args: ['pictures', '--update-snapshots'], env: { PICTURES: path.join(WORK, `${name}-a`) } })
      const r = await suite(name, after, { args: ['pictures'], env: { PICTURES: path.join(WORK, `${name}-a`), VIDEO: 'on', TRACE: 'off' } })
      return { 'pictures that differ': r.failed.length, ms: r.ms, which: r.failed.map((f) => f.split(': ')[1]).join(' ') }
    })
    table('Release b against pictures of release a', results.changed)
    for (const name of suites) await suite(name, after, { args: ['--update-snapshots'], env: { PICTURES: path.join(WORK, `${name}-b`) } })
    results.regression = await each(async (name) => {
      const rows = [], methods = {}
      for (let i = 0; i < RUNS; i++) {
        const r = await suite(name, after, { watch: PERIOD, env: { PICTURES: path.join(WORK, `${name}-b`), VIDEO: 'on', TRACE: 'off' } })
        const parts = split(r, await get(`${after.url}/timeline`), PERIOD)
        rows.push({ passed: r.passed, failed: r.failed.length, 'whole run, ms': r.ms, 'Playwright and Node': parts.node, 'the browser works': parts.browser, 'network and server': parts.network, 'nobody works (timers, animations)': parts.nobody,
          'CPU of the browser, ms': r.eye.cpuMs.browser, 'CPU of Node, ms': r.eye.cpuMs.node, 'CPU of ffmpeg, ms': r.eye.cpuMs.ffmpeg,
          'start of a browser, ms': median(r.notes.flatMap((n) => n.browsers.map((b) => b.first - b.at))) })
        if (r.failed.length) {
          // The next run writes over them.
          const kept = path.join(WORK, `failed-${name}-${i + 1}`)
          fs.cpSync(path.join(WORK, name, 'results'), kept, { recursive: true, filter: (f) => fs.statSync(f).isDirectory() || f.endsWith('.png') })
          console.log(name, 'failed:', r.failed, 'pictures in', kept)
        }
        if (i === 0) for (const n of r.notes) for (const [k, v] of Object.entries(n.methods)) { const m = (methods[k] ??= { count: 0, ms: 0 }); m.count += v.count; m.ms += v.ms }
      }
      fs.writeFileSync(path.join(WORK, `methods-${name}.json`), JSON.stringify(methods))
      return middle(rows)
    })
    table('Regression run, 1 worker, videos of everything', results.regression)
  }
  if (only.has('plain')) {
    results.plain = await each(async (name) => {
      const env = { VIDEO: 'off', TRACE: 'off' }, rows = []
      for (let i = 0; i < RUNS; i++) {
        const r = await suite(name, after, { watch: 50, args: ['--ignore-snapshots'], env })
        check(name, r)
        rows.push({ passed: r.passed, failed: r.failed.length, 'whole run, ms': r.ms, 'CPU of the browser, ms': r.eye.cpuMs.browser })
      }
      return middle(rows)
    })
    table('The full suite, 1 worker, no videos or traces', results.plain)
  }
  // The usual case before a deployment, and the one that shows what a failure leaves behind.
  for (const [part, title, env] of [['passing', 'Full suite as in CI, 4 workers, every test passes', {}], ['ci', 'Full suite as in CI, 4 workers, 2 tests fail twice', { BROKEN: '1' }]]) {
    if (!only.has(part)) continue
    results[part] = await each(async (name) => {
      const rows = []
      for (let i = 0; i < RUNS; i++) {
        const r = await suite(name, after, { watch: 50, args: ['--ignore-snapshots'], env: { WORKERS: '4', RETRIES: '1', ...env } })
        if (part === 'passing') check(name, r)
        const kept = fs.readdirSync(path.join(r.out, 'results'), { recursive: true })
        rows.push({ passed: r.passed, failed: r.failed.length, 'whole run, ms': r.ms, 'CPU of the browser, ms': r.eye.cpuMs.browser, 'CPU of Node, ms': r.eye.cpuMs.node, 'CPU of ffmpeg, ms': r.eye.cpuMs.ffmpeg, traces: kept.filter((f) => f.endsWith('.zip')).length, videos: kept.filter((f) => f.endsWith('.webm')).length, ...lastLane(r) })
        if (i === RUNS - 1) printLanes(name, r)
      }
      return middle(rows)
    })
    table(title, results[part])
  }
  if (only.has('memory')) {
    results.memory = await each(async (name) => {
      const row = {}
      for (const workers of [1, 4, 8]) {
        const r = await suite(name, after, { memory: true, args: ['--ignore-snapshots', '--repeat-each', workers > 4 ? '2' : '1'], env: { WORKERS: `${workers}` } })
        check(name, r)
        row[`browsers, ${workers} workers, MB`] = r.eye.peakMB.browser
        row[`everything, ${workers} workers, MB`] = r.eye.peakMB.all
        row[`run, ${workers} workers, ms`] = r.ms
      }
      return row
    })
    table('Peak memory of the full suite', results.memory)
  }
  if (only.has('dev')) {
    const near = await deploy('a', 4503, 0)
    results.dev = await each(async (name) => {
      const folder = path.join(HERE, 'out', 'dev'), notes = path.join(WORK, 'notes')
      for (const d of [folder, notes]) fs.rmSync(d, { recursive: true, force: true })
      fs.cpSync(path.join(HERE, 'app'), folder, { recursive: true, filter: (f) => !/dist/.test(f) })
      fs.mkdirSync(notes)
      const vite = spawn('node', ['node_modules/vite/bin/vite.js', folder, '--port', '4504'], { cwd: HERE, stdio: ['ignore', 'pipe', 'inherit'], env: { ...process.env, API: near.url } })
      await new Promise((r) => { vite.stdout.on('data', (d) => /4504/.test(d) && r()) })
      const other = name === 'lightpanda' ? spawn(browsers[name], ['serve', '--host', '127.0.0.1', '--port', '4505'], { stdio: 'ignore', env: { ...process.env, LIGHTPANDA_DISABLE_TELEMETRY: 'true' } }) : null
      if (other) await new Promise((r) => { setTimeout(r, 500) })
      const from = performance.now()
      const p = spawn('node', ['dev.mjs', 'http://127.0.0.1:4504', path.join(folder, 'src')], { cwd: HERE, stdio: ['ignore', 'pipe', 'inherit'], env: { ...process.env, BROWSER: browsers[name], LOOP_WATCH: notes, NODE_OPTIONS: `--require ${HERE}/watch.cjs`, WHO: path.join(WORK, 'who'), ...(other && { CDP: 'http://127.0.0.1:4505', ROOT: other.pid }) } })
      let said = ''
      p.stdout.on('data', (d) => { said += d })
      const eye = spawn(path.join(WORK, 'who'), [other?.pid ?? p.pid, browsers[name], '50', 'memory'], { stdio: ['pipe', 'pipe', 'inherit'] })
      let seen = ''
      eye.stdout.on('data', (d) => { seen += d })
      await new Promise((r) => { p.on('exit', r) })
      const ms = performance.now() - from
      eye.stdin.end()
      await new Promise((r) => { eye.stdout.on('end', r) })
      vite.kill()
      other?.kill()
      const { times, problems } = JSON.parse(said), e = JSON.parse(seen)
      if (Object.keys(problems).length) console.log(name, 'could not:', problems)
      return { ...times, 'all of it, ms': ms, 'CPU of the browser, ms': e.cpuMs.browser, 'peak memory of the browser, MB': e.peakMB.browser }
    }, Object.keys(browsers))
    near.stop()
    table('Development with Vite, ms', results.dev)
    results.watching = {}
    for (const [name, env] of [['as it comes', {}], ['with fs.watch', { FS_WATCH: '1' }]]) results.watching[name] = { 'Vite notices a changed file, ms': await notices(env) }
    table("Vite's file watcher, without a browser", results.watching)
  }
  if (only.has('recordings')) {
    results.recordings = {}
    const ways = suites.map((n) => [n, `${n}, by Playwright`, { VIDEO: 'on' }])
    if (browsers.ours) ways.push(['ours', 'ours, by the browser', { VIDEO: 'off', PROOF: '1' }])
    for (const [name, title, env] of ways) {
      const rows = []
      for (let i = 0; i < RUNS; i++) {
        const r = await suite(name, after, { watch: 50, args: ['--ignore-snapshots'], env: { TRACE: 'off', ...env } })
        const results = path.join(r.out, 'results'), files = fs.readdirSync(results, { recursive: true }).filter((f) => /(^|\/)(video\.webm|proof\.mp4)$/.test(f))
        rows.push({ passed: r.passed, failed: r.failed.length, 'whole run, ms': r.ms, 'CPU of the browser, ms': r.eye.cpuMs.browser, 'CPU of Node, ms': r.eye.cpuMs.node, 'CPU of ffmpeg, ms': r.eye.cpuMs.ffmpeg, recordings: files.length, 'all recordings, KB': files.reduce((n, f) => n + fs.statSync(path.join(results, f)).size, 0) / 1000 })
      }
      results.recordings[title] = middle(rows)
    }
    table('A recording of every test, 1 worker', results.recordings)
  }
  if (only.has('compare') && browsers.ours) {
    const states = []
    for (const [i, site] of [before, after].entries()) {
      const r = await suite('ours', site, { args: ['--project=sign in'] })
      states.push(path.join(WORK, `state-${i}.json`))
      fs.copyFileSync(path.join(r.out, 'session.json'), states[i])
    }
    const pages = ['/', '/orders', '/orders/new', '/customers', '/settings'], times = []
    let r
    for (let i = 0; i < RUNS; i++) {
      const from = performance.now()
      r = spawnSync(browsers.ours, ['compare', before.url, after.url, '--insecure', '--out', path.join(WORK, 'compared'), ...states.flatMap((s) => ['--state', s]), ...pages.flatMap((p) => ['--path', p])], { cwd: WORK, encoding: 'utf8', env: { ...process.env, PWD: WORK } })
      times.push(performance.now() - from)
    }
    if (r.status !== 5) console.log('compare was meant to find changes:', r.status, r.stdout, r.stderr)
    results.compare = { ours: { pages: pages.length, 'whole command, ms': median(times) } }
    table('Two deployments in one command', results.compare)
  }
} finally {
  before.stop()
  after.stop()
}
if (opt.json) fs.writeFileSync(opt.json, JSON.stringify(results, null, 1))
console.log(`\nfiles are in ${WORK}`)
