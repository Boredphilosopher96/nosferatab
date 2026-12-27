// How long the browser takes to start, until it listens:
//   node harness/perf/start.mjs BINARY [RUNS]
// On macOS also with the setting there already that makes it start itself again (program/main.c).
import { spawn } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
const [bin, runs = '40'] = process.argv.slice(2)
const home = fs.mkdtempSync(path.join(os.tmpdir(), 'nosferatab-start-'))
const once = (env) => new Promise((done, fail) => {
  const at = performance.now(), p = spawn(path.resolve(bin), ['--remote-debugging-port=0'], { stdio: ['ignore', 'ignore', 'pipe'], env: { ...process.env, NOSFERATAB_HOME: home, ...env } })
  let said = '', took = 0
  p.stderr.on('data', (d) => { if (!took && /DevTools listening/.test(said += d)) { took = performance.now() - at; p.kill() } })
  p.on('error', fail)
  p.on('exit', () => (took ? done(took) : fail(new Error(`ended early: ${said}`))))
})
const ways = { 'as it is': {}, ...process.platform === 'darwin' && { 'with the setting': { MallocLargeCache: '0' } } }
const times = Object.fromEntries(Object.keys(ways).map((w) => [w, []]))
for (let i = 0; i < +runs; i++) for (const [w, env] of Object.entries(ways)) times[w].push(await once(env))
for (const [w, all] of Object.entries(times)) {
  all.sort((a, b) => a - b)
  console.log(`${w}: ${all[0].toFixed(1)} ms at best, ${all[all.length >> 1].toFixed(1)} in the middle of ${runs}`)
}
fs.rmSync(home, { recursive: true })
