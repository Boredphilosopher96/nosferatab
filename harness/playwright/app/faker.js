// A service worker that lets the page make up the answers, as Mock Service Worker does.
self.addEventListener('install', () => skipWaiting())
self.addEventListener('activate', (e) => e.waitUntil(clients.claim()))
const ask = async (id, path) => {
  const client = await clients.get(id), { port1, port2 } = new MessageChannel()
  return new Promise((done) => {
    port1.onmessage = (m) => done(m.data)
    client.postMessage(path, [port2])
  })
}
self.addEventListener('fetch', (e) => {
  const { pathname } = new URL(e.request.url)
  if (pathname === '/old') e.respondWith(Response.redirect('/new', 302))
  if (pathname === '/new') e.respondWith(new Response('made up'))
  if (pathname === '/pieces' || pathname === '/endless') e.respondWith(ask(e.clientId, pathname).then((body) => new Response(body)))
})
