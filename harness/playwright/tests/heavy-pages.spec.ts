import { test, expect } from '@playwright/test'

// All pages of a lane share one heap. A long suite of a heavy app opens and closes hundreds of them, and none has
// a process of its own whose end would give everything back.
test('heavy pages that have closed leave the heap', async ({ browser }) => {
  const used = async (rows: number) => {
    const context = await browser.newContext(), page = await context.newPage()
    await page.route('**/heavy', r => r.fulfill({
      contentType: 'text/html',
      body: `<!doctype html><h1>Rows</h1><script>rows = Array.from({ length: ${rows} }, (_, i) => ({ i, name: 'customer ' + i, amount: i * 1.5, tags: ['a' + i, 'b'], when: { day: i % 30, month: i % 12 } }))</script>`,
    }))
    await page.goto('http://heavy.test/heavy')
    await page.waitForTimeout(300)
    const heap = await (await context.newCDPSession(page)).send('Runtime.getHeapUsage')
    await context.close()
    return heap.usedSize / 2 ** 20
  }
  const first = await used(1_700_000)
  for (let i = 0; i < 3; i++) expect(await used(1_700_000)).toBeLessThan(first * 1.3)
  expect(await used(1)).toBeLessThan(40)
})
