// A service worker that answers for one address and passes the rest on.
importScripts('/part.js')
self.addEventListener('install', (e) => e.waitUntil(skipWaiting()))
self.addEventListener('activate', (e) => e.waitUntil(clients.claim()))
self.addEventListener('fetch', (e) => {
  const { pathname } = new URL(e.request.url)
  if (pathname === '/greeting') e.respondWith(new Response(greeting))
  else if (pathname === '/account.html' && e.request.destination === 'iframe') {
    e.respondWith(new Response(`<p>${e.resultingClientId ? 'known' : 'unknown'}</p>`, { headers: { 'content-type': 'text/html' } }))
  } else if (pathname === '/passed') e.respondWith(fetch('/from-worker'))
})
