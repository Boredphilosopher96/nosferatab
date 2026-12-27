// What a browser's memory consists of on macOS while an app is developed with Vite.
//   node harness/perf/loop/memory-mac.mjs OUT NAME=BINARY...
// Each browser does the same steps. After each the footprint now, and `vmmap -summary` in OUT.
// A browser of one process also has its highest value so far. Those of several processes were not at the same moment, so
// their sum would be too high: measure.mjs has the peak of all.
import { createRequire } from 'node:module'
import fs from 'node:fs'
import path from 'node:path'
import { execFileSync, spawn, spawnSync } from 'node:child_process'
const [out, ...list] = process.argv.slice(2)
const L = import.meta.dirname
if (!fs.existsSync(`${L}/node_modules`)) spawnSync('npm', ['ci', '--no-audit', '--no-fund'], { cwd: L, stdio: 'inherit' })
if (!fs.existsSync(`${L}/app/dist-a`)) spawnSync('npx', ['vite', 'build', 'app', '--outDir', 'dist-a'], { cwd: L, stdio: 'inherit', env: { ...process.env, VITE_RELEASE: 'a' } })
const { chromium } = createRequire(import.meta.url)('@playwright/test')
fs.mkdirSync(out, { recursive: true })
const sleep = (ms) => new Promise((r) => { setTimeout(r, ms) })
const api = spawn('node', ['server.mjs', 4603, 'app/dist-a', 0], { cwd: L, stdio: ['ignore', 'pipe', 'inherit'] })
await new Promise((r) => { api.stdout.once('data', r) })
const url = 'http://127.0.0.1:4604'
for (const one of list) {
  const [name, bin] = [one.slice(0, one.indexOf('=')), fs.realpathSync(one.slice(one.indexOf('=') + 1))]
  const folder = `${L}/out/mac`
  fs.rmSync(folder, { recursive: true, force: true })
  fs.cpSync(`${L}/app`, folder, { recursive: true, filter: (f) => !/dist/.test(f) })
  const vite = spawn('node', ['node_modules/vite/bin/vite.js', folder, '--port', '4604'], { cwd: L, stdio: ['ignore', 'pipe', 'inherit'], env: { ...process.env, API: 'https://127.0.0.1:4603' } })
  await new Promise((r) => { vite.stdout.on('data', (d) => /4604/.test(d) && r()) })
  // Only children of this script, so that no other browser is counted.
  const pids = () => {
    const all = execFileSync('ps', ['-axo', 'pid=,ppid=,comm='], { encoding: 'utf8' }).trim().split('\n').map((l) => /^\s*(\d+)\s+(\d+)\s+(.*)$/.exec(l).slice(1))
    const ours = new Set([`${process.pid}`])
    for (let more = true; more;) { more = false; for (const [p, q] of all) if (ours.has(q) && !ours.has(p)) { ours.add(p); more = true } }
    return all.filter(([p, , c]) => ours.has(p) && (c === bin || path.basename(c) === path.basename(bin))).map(([p]) => p)
  }
  const mb = (s) => { const m = /([\d.]+)\s*(B|KB|MB|GB)/.exec(s ?? ''); return m ? m[1] * { B: 1 / 1048576, KB: 1 / 1024, MB: 1, GB: 1024 }[m[2]] : 0 }
  const row = []
  const look = async (what, wants_map) => {
    let now = 0, peak = 0
    const all = pids()
    for (const p of all) {
      const f = spawnSync('footprint', ['-p', p], { encoding: 'utf8' }).stdout
      now += mb(/phys_footprint:\s*(.*)/.exec(f)?.[1])
      peak += mb(/phys_footprint_peak:\s*(.*)/.exec(f)?.[1])
      if (wants_map) {
        fs.writeFileSync(`${out}/${name}-${what}-${p}.footprint.txt`, f)
        fs.writeFileSync(`${out}/${name}-${what}-${p}.vmmap.txt`, spawnSync('vmmap', ['-summary', p], { encoding: 'utf8' }).stdout)
      }
    }
    row.push(`${what} ${now.toFixed(0)}${all.length === 1 ? ` (${peak.toFixed(0)})` : ''}`)
  }
  const b = await chromium.launch({ executablePath: bin })
  const c = await b.newContext({ viewport: { width: 1280, height: 720 } }), p = await c.newPage()
  await look('empty', true)
  await p.goto(`${url}/login`)
  await p.getByLabel('Email').fill('tester@example.com')
  await p.getByLabel('Password').fill('made-up-password')
  await p.getByRole('button', { name: 'Sign in' }).click()
  await p.getByText('tester@example.com').waitFor()
  await look('signed-in', true)
  const heading = (t) => p.getByRole('heading', { name: t, exact: true }).waitFor({ timeout: 5000 })
  await p.goto(`${url}/settings`)
  await heading('Settings')
  await look('settings', false)
  let title = 'Settings'
  const edit = (f, g) => fs.writeFileSync(`${folder}/src/${f}`, g(fs.readFileSync(`${folder}/src/${f}`, 'utf8')))
  for (let i = 1; i <= 8; i++) {
    await sleep(200)
    const to = `Settings ${i}`
    edit('Settings.jsx', (s) => s.replace(`<h1>${title}</h1>`, `<h1>${to}</h1>`))
    await heading(title = to)
    await p.screenshot()
  }
  await look('changes', false)
  for (let i = 1; i <= 5; i++) {
    await sleep(200)
    await p.evaluate(() => { window.isOld = true })
    edit('main.jsx', (s) => `${s}\n`)
    await p.waitForFunction(() => !window.isOld && document.querySelector('h1'), null, { timeout: 5000 })
    await heading(title)
  }
  await look('reloads', true)
  await sleep(4000)
  await look('rest', true)
  await p.goto(`${url}/orders`)
  await p.getByText('240 orders').waitFor({ timeout: 5000 })
  await p.screenshot()
  await look('orders', true)
  await b.close()
  vite.kill()
  await sleep(500)
  console.log(name, 'MB:', row.join(', '))
}
api.kill()
process.exit()
