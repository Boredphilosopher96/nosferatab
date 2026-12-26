// The small app that the tests use.
import http from 'node:http'
import fs from 'node:fs'
import path from 'node:path'

const HERE = import.meta.dirname
/// Where a page takes a break on its way, as one that a server renders in steps.
const BREAK = '<!--break-->'
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css' }
const GOODS = [
  { id: 1, name: 'Red mug', price: 12.5 }, { id: 2, name: 'Blue mug', price: 14 },
  { id: 3, name: 'Tea pot', price: 1239.99 }, { id: 4, name: 'Spoon', price: 3 },
]

function answer(q, s) {
  const url = new URL(q.url, 'http://x')
  if (url.pathname === '/api/goods') {
    const word = (url.searchParams.get('q') ?? '').toLowerCase()
    s.setHeader('content-type', 'application/json')
    return s.end(JSON.stringify(GOODS.filter((g) => g.name.toLowerCase().includes(word))))
  }
  if (url.pathname === '/api/login') {
    let body = ''
    q.on('data', (d) => { body += d })
    q.on('end', () => {
      const f = new URLSearchParams(body)
      if (f.get('password') !== 'made-up') { s.writeHead(303, { location: '/login.html?wrong' }); return s.end() }
      s.writeHead(303, { location: '/account.html', 'set-cookie': `user=${encodeURIComponent(f.get('name'))}; Path=/; SameSite=Lax` })
      s.end()
    })
    return
  }
  if (url.pathname === '/report.csv') {
    s.writeHead(200, { 'content-type': 'text/csv', 'content-disposition': 'attachment; filename="report.csv"' })
    return s.end('name,price\nRed mug,12.5\n')
  }
  if (url.pathname.startsWith('/private/')) {
    const ok = q.headers.authorization === `Basic ${Buffer.from('ann:made-up').toString('base64')}`
    s.writeHead(ok ? 200 : 401, { 'content-type': 'text/html', ...ok ? {} : { 'www-authenticate': 'Basic realm="Private"' } })
    return s.end(ok ? '<h1>Welcome Ann</h1><iframe name=inner src=/private/inner></iframe>' : '<h1>Not for you</h1>')
  }
  const name = path.basename(url.pathname === '/' ? 'index.html' : url.pathname)
  const file = path.join(HERE, name)
  if (name === 'server.mjs' || !fs.existsSync(file)) { s.writeHead(404); return s.end('not found') }
  s.writeHead(200, { 'content-type': TYPES[path.extname(name)] ?? 'application/octet-stream' })
  const pieces = fs.readFileSync(file).toString('latin1').split(BREAK)
  const send = () => {
    const piece = Buffer.from(pieces.shift(), 'latin1')
    if (!pieces.length) return s.end(piece)
    s.write(piece)
    setTimeout(send, 400)
  }
  send()
}

http.createServer(answer).listen(Number(process.argv[2]), '127.0.0.1')
