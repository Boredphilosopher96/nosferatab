import { test, expect, type Page, type Frame } from '@playwright/test'

// A page that comes in two pieces, as from a server that renders in steps. What it notes is what it notes in Chromium.
const log = (f: Page | Frame) => f.evaluate(() => (window as any).log)

test('runs a page while it arrives', async ({ page }) => {
  const r = await page.goto('/slow.html', { waitUntil: 'commit' })
  expect(await page.evaluate(() => [document.readyState, document.querySelectorAll('script').length])).toEqual(['loading', 1])
  await page.waitForLoadState('load')
  expect(await log(page)).toEqual(['timer loading', 'second loading', 'deferred interactive', 'DOMContentLoaded interactive', 'load complete'])
  expect(await page.locator('#row').textContent()).toBe('onetwo three')
  expect(await r!.text()).toContain('second')
  const took = await page.evaluate(() => {
    const e = performance.getEntriesByType('navigation')[0] as PerformanceNavigationTiming
    return [e.responseEnd - e.responseStart > 300, e.domInteractive >= e.responseEnd, e.decodedBodySize > 500]
  })
  expect(took).toEqual([true, true, true])
})

test('ends a text where a piece ends', async ({ page }) => {
  await page.goto('/slow.html?text')
  expect((await log(page)).slice(0, 3)).toEqual(['timer loading', '3 nodes, "two" loading', 'second loading'])
  expect(await page.locator('#row').textContent()).toBe('onenew three')
})

test('writes over a page that still arrives', async ({ page }) => {
  await page.goto('/slow.html?write')
  expect(await log(page)).toEqual(['timer loading', 'written loading', 'closed complete'])
  await page.waitForTimeout(500)
  expect(await page.evaluate(() => document.body.innerHTML)).toBe('<p>new</p>')
})

test('stops a page that still arrives', async ({ page }) => {
  await page.goto('/slow.html?stop', { waitUntil: 'commit' })
  await page.waitForTimeout(700)
  expect(await log(page)).toEqual(['timer loading', 'stopped complete'])
})

test('runs a frame while it arrives', async ({ page }) => {
  await page.goto('/login.html')
  await page.evaluate(() => { document.body.append(Object.assign(document.createElement('iframe'), { src: '/slow.html', name: 'slow' })) })
  const frame = page.frames()[1]
  await frame.waitForURL('**/slow.html', { waitUntil: 'commit' })
  expect(await frame.evaluate(() => document.readyState)).toBe('loading')
  await frame.waitForLoadState('load')
  expect(await log(frame)).toEqual(['timer loading', 'second loading', 'deferred interactive', 'DOMContentLoaded interactive', 'load complete'])
})
