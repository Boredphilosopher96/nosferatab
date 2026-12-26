import { test, expect } from '@playwright/test'

test('a script may work for as long as it wants', async ({ page }) => {
  expect(await page.evaluate(() => {
    const start = Date.now()
    while (Date.now() - start < 16_000);
    return 'done'
  })).toBe('done')
})

test('closing a page ends a script that never would', async ({ browser }) => {
  const [stuck, other] = [await browser.newContext(), await browser.newContext()]
  const [bad, good] = [await stuck.newPage(), await other.newPage()]
  bad.evaluate(() => { for (;;); }).catch(() => {})
  await good.waitForTimeout(500)
  await stuck.close()
  const start = Date.now()
  expect(await good.evaluate(() => 1 + 1)).toBe(2)
  expect(Date.now() - start).toBeLessThan(5000)
})
