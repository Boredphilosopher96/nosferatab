// How long a browser takes to end once its driver says so, after it showed the app some times:
//
//   node harness/perf/loop/close.mjs BROWSER [PAGES]
//
// Playwright waits for that after the last test of every worker. Needs app/dist-b, which measure.mjs builds.
import path from 'node:path'
import { spawn } from 'node:child_process'
import { chromium } from '@playwright/test'

const [browser, pages = '6'] = process.argv.slice(2), HERE = import.meta.dirname
const server = spawn('node', ['server.mjs', '4506', 'app/dist-b', '0'], { cwd: HERE, stdio: ['ignore', 'pipe', 'inherit'] })
await new Promise((r) => { server.stdout.once('data', r) })

// Straight over the pipe, to tell the answer from the end of the process.
async function direct() {
  const p = spawn(browser, ['--headless', '--no-sandbox', '--no-startup-window', '--remote-debugging-pipe'], { stdio: ['ignore', 'ignore', 'pipe', 'pipe', 'pipe'] })
  p.stderr.resume()
  const waiting = new Map()
  let left = Buffer.alloc(0), id = 0
  p.stdio[4].on('data', (d) => {
    left = Buffer.concat([left, d])
    for (let i; (i = left.indexOf(0)) >= 0; left = left.subarray(i + 1)) { const m = JSON.parse(left.subarray(0, i)); waiting.get(m.id)?.(m.result) }
  })
  const send = (method, params = {}, sessionId) => new Promise((r) => { waiting.set(++id, r); p.stdio[3].write(`${JSON.stringify({ id, method, params, sessionId })}\0`) })
  for (let i = 0; i < Number(pages); i++) {
    const { browserContextId } = await send('Target.createBrowserContext')
    const { targetId } = await send('Target.createTarget', { url: 'about:blank', browserContextId })
    const { sessionId } = await send('Target.attachToTarget', { targetId, flatten: true })
    await send('Security.setIgnoreCertificateErrors', { ignore: true }, sessionId)
    await send('Page.navigate', { url: 'https://127.0.0.1:4506/' }, sessionId)
    await new Promise((r) => { setTimeout(r, 150) })
    await send('Target.disposeBrowserContext', { browserContextId })
  }
  const from = performance.now(), at = {}
  const ends = [['answer', send('Browser.close')], ['pipe closed', new Promise((r) => { p.stdio[4].on('close', r) })], ['process ended', new Promise((r) => { p.on('exit', r) })], ['stderr closed', new Promise((r) => { p.on('close', r) })]]
  await Promise.all(ends.map(async ([name, done]) => { await done; at[name] = Math.round((performance.now() - from) * 10) / 10 }))
  return at
}
async function throughPlaywright() {
  const b = await chromium.launch({ executablePath: browser })
  for (let i = 0; i < Number(pages); i++) {
    const c = await b.newContext({ ignoreHTTPSErrors: true }), p = await c.newPage()
    await p.goto('https://127.0.0.1:4506/')
    await c.close()
  }
  const from = performance.now()
  await b.close()
  return Math.round((performance.now() - from) * 10) / 10
}
for (let i = 0; i < 5; i++) console.log(path.basename(browser), 'ms from "close":', JSON.stringify(await direct()), 'browser.close() of Playwright:', await throughPlaywright())
server.kill()
