// An app that is opened again and again, each time in a new context, as a test suite does. The browser may know by then
// which files the page is going to need. Nobody may see a difference by that.
import { expect, test } from '@playwright/test'
import type { Browser, Page } from '@playwright/test'
import fs from 'node:fs'
import http from 'node:http'
import type { AddressInfo } from 'node:net'

const LONG = { 'cache-control': 'public, max-age=31536000, immutable' }

/// A small app: the page has a script, that one loads another after a request for data. `build` is in the names of its files.
async function serve(cache: Record<string, string> = LONG) {
  const app = { build: 1, asked: [] as string[], url: '', close: () => server.close() }
  const server = http.createServer((q, r) => {
    app.asked.push(q.url!)
    const send = (status: number, type: string, body: string, more = {}) => setTimeout(() => r.writeHead(status, { 'content-type': type, ...more }).end(body), 15)
    const b = app.build
    if (q.url === `/main-${b}.js`) return send(200, 'text/javascript', `const r = await fetch('/data'); const { show } = await import('./part-${b}.js'); show(await r.text())`, cache)
    if (q.url === `/part-${b}.js`) return send(200, 'text/javascript', `export const show = (t) => { document.querySelector('h1').textContent = t + ' ${b}' }`, cache)
    if (q.url === '/data') return send(200, 'text/plain', 'ready')
    if (q.url === '/' || q.url === '/bare') return send(200, 'text/html', `<!doctype html><link rel=icon href=data:,><h1></h1>${q.url === '/' ? `<script type=module src=/main-${b}.js></script>` : ''}`)
    send(404, 'text/plain', 'gone')
  })
  await new Promise<void>((done) => { server.listen(0, '127.0.0.1', done) })
  app.url = `http://127.0.0.1:${(server.address() as AddressInfo).port}`
  return app
}

/// Everything that a test can hear of one visit.
async function visit(browser: Browser, url: string, har: string, prepare = async (_page: Page) => {}) {
  const context = await browser.newContext({ recordHar: { path: har } })
  const page = await context.newPage()
  const events: string[] = [], problems: string[] = []
  const name = (u: string) => u.replace(url, '')
  page.on('request', (q) => events.push(`asks ${name(q.url())}`))
  page.on('requestfinished', (q) => events.push(`has ${name(q.url())}`))
  page.on('requestfailed', (q) => problems.push(`failed ${name(q.url())}`))
  page.on('console', (m) => problems.push(m.text()))
  await prepare(page)
  await page.goto(url, { waitUntil: 'networkidle' })
  const timing = await page.evaluate(() => performance.getEntriesByType('resource').map((e) => {
    const r = e as PerformanceResourceTiming
    const steps = [r.startTime, r.fetchStart, r.requestStart, r.responseStart, r.responseEnd]
    return [new URL(r.name).pathname, r.transferSize > 0, r.decodedBodySize, steps.every((x, i) => !i || x >= steps[i - 1])]
  }))
  const title = await page.locator('h1').textContent()
  await context.close()
  const entries = JSON.parse(fs.readFileSync(har, 'utf8')).log.entries.map((e: any) => [name(e.request.url), e.response.status, e.response.content.size])
  return { events, problems, timing, title, entries }
}

// Files that can't change come from the server once for all contexts (engine/net/lasting.blood), others once a visit.
for (const [kind, cache, times] of [['unchanging', LONG, 1], ['other', { 'cache-control': 'public, max-age=3600' }, 4]] as const) {
  test(`each visit in a new context looks like the first, with ${kind} files`, async ({ browser }, info) => {
    const app = await serve(cache)
    const first = await visit(browser, app.url + '/', info.outputPath('0.har'))
    expect(first.title).toBe('ready 1')
    expect(first.events).toHaveLength(8)
    expect(first.problems).toEqual([])
    for (let i = 1; i < 4; i++) {
      expect(await visit(browser, app.url + '/', info.outputPath(`${i}.har`))).toEqual(first)
    }
    const count = (x: string) => app.asked.filter((y) => y === x).length
    expect(['/', '/data', '/main-1.js', '/part-1.js'].map(count)).toEqual([4, 4, times, times])
    expect(app.asked).toHaveLength(8 + 2 * times)
    app.close()
  })
}

test('files of an old build leave no trace', async ({ browser }, info) => {
  const app = await serve()
  const old = await visit(browser, app.url + '/', info.outputPath('old.har'))
  app.build = 2
  for (const n of ['new', 'later']) {
    const now = await visit(browser, app.url + '/', info.outputPath(`${n}.har`))
    expect(now.title).toBe('ready 2')
    expect(now.problems).toEqual([])
    expect(JSON.stringify([now.events, now.timing, now.entries])).toBe(JSON.stringify([old.events, old.timing, old.entries]).replaceAll('-1.js', '-2.js'))
  }
  expect(app.asked.filter((x) => x === '/main-1.js').length).toBeLessThan(3)
  app.close()
})

test('a test that answers requests itself keeps the server out', async ({ browser }, info) => {
  const app = await serve()
  await visit(browser, app.url + '/', info.outputPath('plain.har'))
  app.asked.length = 0
  const mocked = await visit(browser, app.url + '/', info.outputPath('mocked.har'), (page) => page.route('**/*.js', (route) => route.fulfill({ contentType: 'text/javascript', body: `document.querySelector('h1').textContent = 'made up'` })))
  expect(mocked.title).toBe('made up')
  expect(app.asked).toEqual(['/'])
  app.close()
})
