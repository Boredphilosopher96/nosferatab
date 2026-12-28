// Records a small suite twice with different secrets, compares the files, and replays them with a server that has no data.
//
//   node tools/replay/check.mjs out/nosferatab      (needs harness/playwright's npm packages)
import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import fs from 'node:fs'
import http from 'node:http'
import os from 'node:os'
import path from 'node:path'

const browser = path.resolve(process.argv[2] ?? 'out/nosferatab'), HERE = import.meta.dirname
const MODULES = path.resolve(HERE, '../../harness/playwright/node_modules')
const root = fs.mkdtempSync(path.join(fs.realpathSync(os.tmpdir()), 'replay-'))
const put = (name, text) => { fs.mkdirSync(path.dirname(path.join(root, name)), { recursive: true }); fs.writeFileSync(path.join(root, name), text) }

// The server: a sign-in, a list for each session, and an answer that gives the session away.
let secret = '', asked = [], script = ''
const lists = new Map()
const PAGE = '<!doctype html><button id=add>Add</button><button id=leak>Leak</button><button id=both>Both</button><p id=n></p><script src=/app.js></script>'
const APP = `const n = document.getElementById('n'), ask = (u, body) => fetch(u, { headers: { 'x-csrf': document.cookie.slice(5), ...(body && { 'content-type': 'application/json' }) }, ...(body && { method: 'POST', body: JSON.stringify(body) }) })
const show = async () => { const r = await ask('/api/list'); n.textContent = r.ok ? (await r.json()).join() : r.status }
show()
document.getElementById('add').onclick = async () => { await ask('/api/list', { price: 5 }); await show() }
document.getElementById('leak').onclick = async () => { n.textContent = 'got ' + (await (await ask('/api/me')).json()).name }
document.getElementById('both').onclick = async () => { await Promise.all([ask('/api/list', { price: 6 }), ask('/api/list')]); n.textContent = 'both' }`
const server = http.createServer(async (q, r) => {
  let body = ''
  for await (const d of q) body += d
  if (q.url === '/') return r.end(PAGE)
  if (q.url === '/app.js') { r.setHeader('content-type', 'text/javascript'); return r.end(script) }
  if (!q.url.startsWith('/api/')) { r.statusCode = 404; return r.end() }
  asked.push(`${q.method} ${q.url}`)
  const id = `${/id=([\w-]+)/.exec(q.headers.cookie)?.[1]} ${q.headers['x-copy']}`
  r.setHeader('content-type', 'application/json')
  r.setHeader('x-request', secret)
  if (!id.startsWith(secret)) { r.statusCode = 401; return r.end('{}') }
  const list = lists.get(id) ?? [1, 2]
  await new Promise((f) => { setTimeout(f, 20) })
  if (q.url === '/api/me') return r.end(JSON.stringify({ name: 'Ada', session: secret }))
  if (q.method === 'POST') { list.push(JSON.parse(body).price); lists.set(id, list); return r.end('{}') }
  r.end(JSON.stringify(list))
})
await new Promise((f) => { server.listen(0, '127.0.0.1', f) })
const URL_ = `http://127.0.0.1:${server.address().port}`

put('package.json', '{"type":"module"}')
put('playwright.config.js', `export default { testDir: 'suite', outputDir: 'out', workers: 2, timeout: 8000, expect: { timeout: 1500 }, reporter: [['json', { outputFile: 'report.json' }]],
  use: { baseURL: process.env.URL_, launchOptions: { executablePath: ${JSON.stringify(browser)} } } }\n`)
put('suite/a.spec.js', `import { test as base, expect } from '@playwright/test'
import { replayed } from ${JSON.stringify(path.join(HERE, 'replay.mjs'))}
const test = replayed(base.extend({
  storageState: async ({}, use) => use({ cookies: [{ name: 'id', value: process.env.SECRET, domain: '127.0.0.1', path: '/', httpOnly: true, secure: false, sameSite: 'Lax', expires: -1 }, { name: 'csrf', value: 'csrf-' + process.env.SECRET, domain: '127.0.0.1', path: '/', httpOnly: false, secure: false, sameSite: 'Lax', expires: -1 }], origins: [] }),
  extraHTTPHeaders: async ({}, use, info) => use({ 'x-copy': info.testId + info.workerIndex + Date.now() }),
}))
test('adds', async ({ page }) => { await page.goto('/'); await expect(page.locator('#n')).toHaveText('1,2'); await page.click('#add'); await expect(page.locator('#n')).toHaveText('1,2,5') })
test('answers by itself', async ({ page }) => { let n = 0; await page.route('**/api/list', (r) => { n++; return r.fulfill({ json: [9] }) }); await page.goto('/'); await expect(page.locator('#n')).toHaveText('9'); expect(n).toBe(1) })
test('gives the session away', async ({ page }) => { await page.goto('/'); await expect(page.locator('#n')).toHaveText('1,2'); await page.click('#leak'); await expect(page.locator('#n')).toHaveText('got Ada') })
test('reads beside a write', async ({ page }) => { await page.goto('/'); await expect(page.locator('#n')).toHaveText('1,2'); await page.click('#both'); await expect(page.locator('#n')).toHaveText('both') })\n`)
fs.symlinkSync(MODULES, path.join(root, 'node_modules'))

async function run(mode, isServed = true, app = APP) {
  secret = isServed ? `made-up-${crypto.randomUUID()}` : 'nobody has this one'
  asked = []
  script = app
  const env = { ...process.env, URL_, SECRET: secret.replaceAll(' ', '-'), NOSFERATAB_REPLAY: mode, NOSFERATAB_HOME: path.join(root, 'home') }
  let text = ''
  const p = spawn(process.execPath, [path.join(MODULES, '@playwright/test/cli.js'), 'test'], { cwd: root, env, timeout: 60_000 })
  p.stdout.on('data', (d) => { text += d })
  p.stderr.on('data', (d) => { text += d })
  await new Promise((f) => { p.on('close', f) })
  const report = JSON.parse(fs.readFileSync(path.join(root, 'report.json'), 'utf8'))
  return { text, tests: Object.fromEntries(report.suites[0].specs.map((s) => [s.title, { ok: s.ok, error: s.tests[0].results[0].errors.map((e) => e.message).join('\n'), notes: s.tests[0].annotations.map((a) => `${a.type}: ${a.description}`) }])) }
}
const files = () => fs.existsSync(path.join(root, 'recordings')) ? fs.readdirSync(path.join(root, 'recordings'), { recursive: true }).filter((n) => n.endsWith('.json')).sort() : []
const read = () => files().map((n) => fs.readFileSync(path.join(root, 'recordings', n), 'utf8')).join('\n')

try {
  const one = await run('record'), first = read(), firstSecret = secret
  assert(Object.values(one.tests).every((t) => t.ok), one.text)
  assert.equal(files().length, 2, `${files()}`)
  assert.equal(first.match(/"status"/g).length, 3, 'an answer of the test itself is not on the recording')
  assert.match(one.tests['gives the session away'].notes[0], /not recorded: GET \/api\/me has a cookie or a token/)
  assert.match(one.tests['reads beside a write'].notes[0], /not recorded: .* at the same time as a request that changes something/)
  await run('record')
  assert.equal(read(), first, 'another secret makes the same file')
  for (const s of [firstSecret, secret]) assert(!first.includes(s))
  assert(!/set-cookie|x-request"|127\.0\.0\.1/i.test(first), first)

  // The server refuses everybody now, and the recorded test doesn't notice.
  const again = await run('', false)
  assert.deepEqual([again.tests.adds.ok, again.tests['answers by itself'].ok, again.tests['gives the session away'].ok], [true, true, false], again.text)
  assert(!asked.includes('POST /api/list') , `${asked}`)

  // A wrong price is no longer the same request.
  const wrong = await run('', false, APP.replace('price: 5', 'price: 500'))
  assert.equal(wrong.tests.adds.ok, false)
  assert.match(wrong.tests.adds.error, /aren't on the recording.*\n +POST \/api\/list/)
  console.log('ok: strict replay, two secrets, a wrong body and two tests that can\'t be recorded')
} finally {
  server.close()
  server.closeAllConnections()
  fs.rmSync(root, { recursive: true, force: true })
}
