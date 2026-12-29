// Checks `nosferatab compare BEFORE AFTER` against two small deployments of its own:
//
//   node tools/deployments-test.mjs out/nosferatab
import assert from 'node:assert/strict'
import fs from 'node:fs'
import http from 'node:http'
import os from 'node:os'
import path from 'node:path'
import { spawn } from 'node:child_process'

const program = path.resolve(process.argv[2] ?? 'out/nosferatab')
const dir = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'nt-deployments-')))
const cookie = 's=made-up'

function deploy(isNew) {
  const page = (body) => `<!doctype html><title>t</title><style>p { margin: ${isNew ? 12 : 10}px 0 } .b p { margin: 0 }</style>${body}`
  const pages = {
    '/': () => page('<p>Hello</p>'),
    '/same': () => page('<div class=b><p>Same</p></div><script>console.error("always")</script>'),
    '/broken': () => page(`<div class=b><p>Looks the same</p></div>${isNew ? '<script>fetch("/gone"); undefinedName()</script>' : ''}`),
    '/clock': () => page(`<div class=b><p id=c>${isNew ? '10:01' : '10:00'}</p></div>`),
    '/kept': () => page('<div class=b><p></p></div><script>document.querySelector("p").textContent = localStorage.getItem("k")</script>'),
    '/busy': () => page('<div class=b><p>x</p></div><script>setInterval(() => fetch("/same"), 50)</script>'),
  }
  const server = http.createServer((q, a) => {
    const signedIn = q.headers.cookie?.includes(cookie), of = pages[q.url.split('?')[0]]
    if (q.url === '/login') return a.end(page('Sign in'))
    if (!of) return a.writeHead(404).end('no')
    if (!signedIn) return a.writeHead(302, { location: '/login' }).end()
    a.setHeader('content-type', 'text/html')
    a.end(of())
  })
  return new Promise((r) => { server.listen(0, '127.0.0.1', () => r({ url: `http://127.0.0.1:${server.address().port}`, close: () => { server.close(); server.closeAllConnections() } })) })
}
const run = (...args) => new Promise((r) => {
  const p = spawn(program, ['compare', ...args], { cwd: dir, env: { ...process.env, NOSFERATAB_HOME: path.join(dir, 'home') } })
  let out = '', err = ''
  p.stdout.on('data', (d) => { out += d })
  p.stderr.on('data', (d) => { err += d })
  p.on('close', (status) => r({ status, out, err })) // At 'exit', output can still be on its way.
})
const [a, b] = await Promise.all([deploy(false), deploy(true)])
try {
  const origins = (value) => [a, b].map((x) => ({ origin: x.url, localStorage: [{ name: 'k', value }] }))
  const state = { cookies: [{ name: 's', value: 'made-up', domain: '127.0.0.1', path: '/', expires: -1, httpOnly: true, secure: false, sameSite: 'Lax' }], origins: origins('kept') }
  fs.writeFileSync(path.join(dir, 'state.json'), JSON.stringify(state))
  fs.writeFileSync(path.join(dir, 'other.json'), JSON.stringify({ ...state, origins: origins('other') }))
  const known = ['--state', 'state.json']

  const all = await run(a.url, b.url, ...known, '--path', '/', '--path', '/same', '--path', '/broken', '--out', 'one')
  assert.equal(all.status, 5, all.out + all.err)
  assert.match(all.out, /^\/: \d+ px differ/m)
  assert.match(all.out, /margin-top 10px -> 12px/)
  assert.match(all.out, /^\/same: no difference$/m)
  assert.match(all.out, /^\/broken: new error: .*undefinedName/m)
  assert.match(all.out, /new error: GET .*gone: status 404/)
  assert.match(all.out, /2 of 3 pages differ/)
  const report = fs.readFileSync(path.join(dir, 'one/report.md'), 'utf8')
  assert.match(report, /2 of 3 pages changed/)
  for (const f of ['start/before.png', 'start/after.png', 'start/difference.png', 'same/after.png']) assert.ok(fs.statSync(path.join(dir, 'one', f)).size > 100, f)
  assert.ok(!fs.existsSync(path.join(dir, 'one/broken/difference.png')))

  const [clock, hidden, one, two, stranger, busy, gone] = await Promise.all([
    run(a.url, b.url, ...known, '--path', '/clock', '--out', 'clock'),
    run(a.url, b.url, ...known, '--path', '/clock', '--hide', '#c', '--out', 'hidden'),
    run(a.url, b.url, ...known, '--path', '/kept', '--out', 'kept'),
    run(a.url, b.url, ...known, '--state', 'other.json', '--path', '/kept', '--out', 'kept2'),
    run(a.url, b.url, '--path', '/same', '--out', 'stranger'),
    run(a.url, b.url, ...known, '--path', '/busy', '--timeout', '2000', '--out', 'busy'),
    run(a.url, 'http://127.0.0.1:1', '--out', 'gone'),
  ])
  assert.equal(clock.status, 5, clock.out)
  assert.equal(hidden.status, 0, hidden.out + hidden.err)
  assert.equal(one.status, 0, one.out + one.err)
  assert.match(two.out, /text.*kept.*other/s)
  assert.match(stranger.out, /both ended at \/login/)
  assert.equal(busy.status, 0, busy.out + busy.err)
  assert.equal(gone.status, 3, gone.out + gone.err)
  assert.match(gone.out, /after: /)
  console.log('comparing two deployments works')
} finally {
  a.close()
  b.close()
  fs.rmSync(dir, { recursive: true, force: true })
}
