import { test, expect } from '@playwright/test'
import http from 'node:http'
import type { AddressInfo } from 'node:net'

// What people do for an app behind a company's sign-in: copy the headers of a real login and send them along.

type Seen = { url: string, cookie?: string, tenant?: string }

/** Two sites: an app, and another that its page asks too. */
async function sites() {
  const seen: Seen[] = []
  const serve = (body: () => string) => new Promise<http.Server>((done) => {
    const s = http.createServer((q, r) => {
      if (q.method !== 'OPTIONS') seen.push({ url: q.url!, cookie: q.headers.cookie, tenant: q.headers['x-tenant'] as string | undefined })
      r.setHeader('content-type', 'text/html')
      r.setHeader('access-control-allow-origin', '*')
      r.setHeader('access-control-allow-headers', '*')
      r.end(body())
    }).listen(0, '127.0.0.1', () => done(s))
  })
  const other = await serve(() => 'other')
  const at = (s: http.Server) => `http://127.0.0.1:${(s.address() as AddressInfo).port}`
  const app = await serve(() => `<h1></h1><script>
    Promise.all([fetch('/api'), fetch('${at(other)}/elsewhere')]).then(() => { document.querySelector('h1').textContent = 'for ' + localStorage.token })
  </script>`)
  return { url: at(app), seen, close: () => { app.close(); other.close() } }
}

const by = (seen: Seen[], url: string) => seen.find((x) => x.url === url)

test('headers, cookies and storage copied from a real login', async ({ page, context }) => {
  const app = await sites()
  await context.addCookies('sid=made-up; theme=dark'.split('; ').map(c => ({ name: c.slice(0, c.indexOf('=')), value: c.slice(c.indexOf('=') + 1), url: app.url })))
  await page.addInitScript(([origin, items]) => { if (location.origin === origin) for (const [k, v] of Object.entries(JSON.parse(items))) localStorage.setItem(k, v as string) }, [app.url, '{"token":"Kim"}'])
  await context.route(url => url.origin === app.url, route => route.fallback({ headers: { ...route.request().headers(), 'x-tenant': 'acme' } }))
  await page.goto(app.url)
  await expect(page.getByRole('heading')).toHaveText('for Kim')
  for (const url of ['/', '/api']) expect(by(app.seen, url)).toEqual({ url, cookie: 'sid=made-up; theme=dark', tenant: 'acme' })
  expect(by(app.seen, '/elsewhere')).toEqual({ url: '/elsewhere', cookie: undefined, tenant: undefined })
  app.close()
})

test('the same from a storage state and extraHTTPHeaders', async ({ browser }) => {
  const app = await sites()
  const context = await browser.newContext({
    extraHTTPHeaders: { 'x-tenant': 'acme' },
    storageState: {
      cookies: [{ name: 'sid', value: 'made-up', domain: '127.0.0.1', path: '/', expires: -1, httpOnly: true, secure: false, sameSite: 'Lax' }],
      origins: [{ origin: app.url, localStorage: [{ name: 'token', value: 'Kim' }] }],
    },
  })
  const page = await context.newPage()
  await page.goto(app.url)
  await expect(page.getByRole('heading')).toHaveText('for Kim')
  expect(by(app.seen, '/api')).toEqual({ url: '/api', cookie: 'sid=made-up', tenant: 'acme' })
  // Playwright sends these to every site.
  expect(by(app.seen, '/elsewhere')?.tenant).toBe('acme')
  await context.close()
  app.close()
})
