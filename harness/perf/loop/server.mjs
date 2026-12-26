// A deployment of the app: HTTPS and HTTP/2, a session cookie, JSON answers, and the delay of a network.
//
//   node server.mjs PORT FOLDER [ONE_WAY_MS]
//
// Every session has orders of its own, so tests that run at once don't meet. GET /timeline answers when requests
// and handshakes were under way, as [from, to] in ms since 1970, so that the time on the network can be told apart.
import fs from 'node:fs'
import http2 from 'node:http2'
import net from 'node:net'
import os from 'node:os'
import path from 'node:path'
import zlib from 'node:zlib'
import crypto from 'node:crypto'
import { execFileSync } from 'node:child_process'

const [port, folder, delay = 10] = [Number(process.argv[2]), process.argv[3], Number(process.argv[4] ?? 10)]
const THINK_MS = 12
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.svg': 'image/svg+xml' }
const now = () => performance.timeOrigin + performance.now()
const busy = []

function certificate() {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'loop-cert-'))
  execFileSync('openssl', ['req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes', '-days', '30', '-subj', '/CN=127.0.0.1', '-addext', 'subjectAltName=IP:127.0.0.1',
    '-keyout', path.join(dir, 'key.pem'), '-out', path.join(dir, 'cert.pem')], { stdio: 'ignore' })
  const made = { key: fs.readFileSync(path.join(dir, 'key.pem')), cert: fs.readFileSync(path.join(dir, 'cert.pem')) }
  fs.rmSync(dir, { recursive: true })
  return made
}

// The same numbers in every run.
function random(seed) { return () => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed / 0x7fffffff } }
const FIRST = ['Ada', 'Bela', 'Chidi', 'Dara', 'Emil', 'Farah', 'Goran', 'Hana', 'Ines', 'Jonas'], LAST = ['Ames', 'Bruun', 'Castell', 'Dietz', 'Egede', 'Farkas', 'Grau', 'Holt']
const CITIES = ['Oslo', 'Porto', 'Lyon', 'Graz', 'Turku', 'Ghent']
const pick = (list, r) => list[Math.floor(r() * list.length)]
const day = (back) => new Date(Date.UTC(2026, 8, 30) - back * 86_400_000).toISOString().slice(0, 10)
const people = (() => { const r = random(3); return FIRST.flatMap((f) => LAST.map((l) => ({ id: `${f}${l}`, name: `${f} ${l}`, city: pick(CITIES, r), spent: Math.floor(r() * 900_000) }))) })()
const orders = () => { const r = random(11); return Array.from({ length: 240 }, (_, i) => ({ id: `L-${1240 - i}`, customer: pick(people, r).name, date: day(Math.floor(i / 3)), status: pick(['paid', 'paid', 'open', 'late'], r), channel: pick(['Web', 'Shop', 'Phone'], r), total: 1000 + Math.floor(r() * 90_000) })) }
function overview(days) {
  const r = random(days)
  return {
    cards: [['Revenue', 4_812_300, 12.4, true], ['Orders', 1_284, 3.1], ['Average order', 3_748, -1.2, true], ['Customers', 812, 5.6]].map(([name, value, change, isMoney]) => ({ name, value: Math.round(value * days / 30), change, isMoney: !!isMoney })),
    series: Array.from({ length: days }, (_, i) => ({ day: day(days - i).slice(5), revenue: Math.round(100_000 + 60_000 * Math.sin(i / 4) + r() * 40_000) })),
    channels: ['Web', 'Shop', 'Phone', 'Partner'].map((name) => ({ name, new: Math.floor(r() * 80), returning: Math.floor(r() * 200) })),
  }
}

const sessions = new Map()
const user = { name: 'Test Person', email: 'tester@example.com' }
const wrong = (status, message) => Object.assign(new Error(message), { status })
function answer(name, query, body, s) {
  if (name === 'me' && !body) return s.user
  if (name === 'me') { if (!body.name) throw wrong(422, 'A name is missing'); s.user = { ...s.user, name: body.name }; return s.user }
  if (name === 'overview') return overview(Number(query.get('days')) || 30)
  if (name === 'customers') return people
  if (name === 'orders') return s.orders
  if (name === 'orders/pay') { s.orders = s.orders.map((o) => (o.id === body.id ? { ...o, status: 'paid' } : o)); return {} }
  if (name === 'orders/add') { s.orders = [{ id: `L-${1241 + s.orders.length - 240}`, customer: body.customer, date: '2026-10-01', status: 'open', channel: 'Web', total: body.total }, ...s.orders]; return {} }
  throw wrong(404, 'No such thing')
}

const files = new Map()
function file(name) {
  if (!files.has(name)) {
    const at = path.join(folder, path.normalize(name))
    const isThere = fs.existsSync(at) && fs.statSync(at).isFile()
    const plain = isThere ? fs.readFileSync(at) : null
    files.set(name, plain && { plain, small: zlib.gzipSync(plain), type: TYPES[path.extname(at)] ?? 'application/octet-stream' })
  }
  return files.get(name)
}

async function serve(q, s) {
  const url = new URL(q.url, 'https://x')
  const send = (status, data, headers = {}) => { s.writeHead(status, { 'content-type': 'application/json', 'cache-control': 'no-store', ...headers }); s.end(typeof data === 'string' || Buffer.isBuffer(data) ? data : JSON.stringify(data)) }
  if (url.pathname === '/timeline') return send(200, busy)
  if (!url.pathname.startsWith('/api/')) {
    const f = file(url.pathname === '/' ? 'index.html' : url.pathname) ?? file('index.html')
    if (!f) return send(404, 'nothing is built')
    const zipped = /gzip/.test(q.headers['accept-encoding'] ?? '')
    return send(200, zipped ? f.small : f.plain, { 'content-type': f.type, 'cache-control': url.pathname.startsWith('/assets/') ? 'max-age=31536000, immutable' : 'no-cache', ...(zipped && { 'content-encoding': 'gzip' }) })
  }
  const parts = []
  for await (const d of q) parts.push(d)
  const body = q.method === 'POST' ? JSON.parse(Buffer.concat(parts).toString() || '{}') : null
  await new Promise((r) => { setTimeout(r, THINK_MS) })
  const name = url.pathname.slice(5), key = /(?:^|; )session=(\w+)/.exec(q.headers.cookie ?? '')?.[1]
  if (name === 'login') {
    if (body.email !== user.email || body.password !== 'made-up-password') return send(401, { message: 'Wrong email or password' })
    const fresh = crypto.randomUUID().replaceAll('-', '')
    sessions.set(fresh, { user, orders: orders() })
    return send(200, {}, { 'set-cookie': `session=${fresh}; Path=/; HttpOnly; Secure; SameSite=Lax` })
  }
  // A saved sign-in is used by many tests at once, so each browser context gets its own copy.
  let mine = sessions.get(key)
  if (!mine) return send(401, { message: 'Sign in first' })
  const copy = q.headers['x-test-copy']
  if (copy) { const k = `${key}${copy}`; mine = sessions.get(k) ?? (sessions.set(k, { user, orders: orders() }), sessions.get(k)) }
  if (name === 'logout') { if (!copy) sessions.delete(key); return send(200, {}, { 'set-cookie': 'session=; Path=/; Max-Age=0; HttpOnly; Secure' }) }
  try { return send(200, answer(name, url.searchParams, body, mine)) } catch (e) { return send(e.status ?? 500, { message: e.message }) }
}

const app = http2.createSecureServer({ ...certificate(), allowHTTP1: true }, (q, s) => {
  const from = now() - delay
  if (q.url !== '/timeline') s.on('close', () => busy.push([from, now() + delay]))
  serve(q, s).catch((e) => { s.writeHead(500); s.end(String(e)) })
})
app.on('error', (e) => { throw e })
app.on('secureConnection', (t) => { if (t.began) busy.push([t.began, now()]) })
app.listen(0, '127.0.0.1', () => {
  const inner = app.address().port
  // Each direction takes `delay` ms, in order. The rate isn't limited.
  const late = (from, to) => {
    const line = []
    let timer = null
    const pass = () => { timer = null; const t = performance.now(); while (line.length && line[0][0] <= t + 0.3) { const [, d] = line.shift(); if (d) to.write(d); else to.end() } if (line.length) timer = setTimeout(pass, line[0][0] - t) }
    const put = (d) => { line.push([performance.now() + delay, d]); timer ??= setTimeout(pass, delay) }
    from.on('data', put)
    from.on('end', () => put(null))
    from.on('error', () => to.destroy())
  }
  net.createServer({ allowHalfOpen: true }, (outer) => {
    const began = now(), tunnel = net.connect({ port: inner, host: '127.0.0.1', allowHalfOpen: true })
    // Until the first answer the client can only wait for the handshake.
    tunnel.once('data', () => busy.push([began, now() + delay]))
    outer.setNoDelay(true)
    tunnel.setNoDelay(true)
    late(outer, tunnel)
    late(tunnel, outer)
    outer.on('close', () => tunnel.destroy())
  }).listen(port, '127.0.0.1', () => console.log(`https://127.0.0.1:${port}/`))
})
