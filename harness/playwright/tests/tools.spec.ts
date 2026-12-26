// What scripts use around a page: its errors, coverage, metrics and a browser that remembers.
import { chromium, expect, test } from '@playwright/test'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

test('errors of the page come with name, message and stack', async ({ page }) => {
  const errors: Error[] = []
  page.on('pageerror', (e) => errors.push(e))
  await page.goto('/account.html')
  await page.evaluate(() => {
    const add = (text: string) => document.head.appendChild(Object.assign(document.createElement('script'), { textContent: text }))
    add('function sell() { throw new TypeError("no price") }\nsetTimeout(sell)')
    add('setTimeout(() => { throw "just text" }, 5)')
    add('setTimeout(() => Promise.reject(new RangeError("too late")), 10)')
    add('setTimeout(() => Promise.reject("nothing more"), 15)')
  })
  await expect.poll(() => errors.length).toBe(4)
  expect(errors.map((e) => [e.name, e.message])).toEqual([
    ['TypeError', 'no price'], ['', 'just text'], ['RangeError', 'too late'], ['', 'nothing more'],
  ])
  expect(errors[0].stack).toContain('at sell')
  const refused = await page.evaluate(() => document.querySelector('[')).catch((e: Error) => e.message)
  expect(refused).toContain("SyntaxError: Failed to execute 'querySelector' on 'Document': '[' is not a valid selector.")
})

test('coverage says which rules and functions were used', async ({ page }) => {
  await Promise.all([page.coverage.startCSSCoverage(), page.coverage.startJSCoverage()])
  await page.route('**/covered.html', (r) => r.fulfill({
    contentType: 'text/html',
    body: '<style>/* é😀 */.a { color: red }\n.b { color: blue }\n@media screen { p.a { margin: 0 } }</style><p class=a>x</p><script>function used() {} function idle() {} used()</script>',
  }))
  await page.goto('/covered.html')
  const [css, js] = [await page.coverage.stopCSSCoverage(), await page.coverage.stopJSCoverage()]
  expect(css.map((c) => c.ranges.map((r) => c.text!.slice(r.start, r.end)))).toEqual([['.a { color: red }', 'screen ', 'p.a { margin: 0 }']])
  const counts = Object.fromEntries(js[0].functions.map((f) => [f.functionName, f.ranges[0].count]))
  expect(counts).toMatchObject({ used: 1, idle: 0 })
  const cdp = await page.context().newCDPSession(page)
  await cdp.send('Performance.enable')
  const { metrics } = await cdp.send('Performance.getMetrics')
  for (const name of ['Nodes', 'JSHeapUsedSize', 'NavigationStart']) {
    expect(metrics.find((m) => m.name === name)!.value).toBeGreaterThan(0)
  }
})

test('a persistent context remembers', async ({ baseURL }) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'remembers-'))
  const seen: unknown[] = []
  for (let i = 0; i < 2; i++) {
    const context = await chromium.launchPersistentContext(folder, { executablePath: process.env.BROWSER, baseURL })
    const [page] = context.pages()
    await page.goto('/account.html')
    seen.push(await page.evaluate(() => {
      const was = [localStorage.getItem('visits'), document.cookie]
      localStorage.setItem('visits', '1')
      document.cookie = 'seen=yes; max-age=600'
      return was
    }), (await context.cookies()).length)
    await context.close()
  }
  expect(seen).toEqual([[null, ''], 1, ['1', 'seen=yes'], 1])
  fs.rmSync(folder, { recursive: true })
})
