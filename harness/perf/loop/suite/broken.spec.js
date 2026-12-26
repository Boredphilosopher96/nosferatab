// Fails on purpose, so that the runner has to keep a trace, a picture and a video.
import { expect, test } from './base.js'

test.skip(!process.env.BROKEN, 'only for the runs that need a failure')
for (const [i, address] of ['/', '/orders'].entries()) {
  test(`something is wrong ${i + 1}`, async ({ page }) => {
    await page.goto(address)
    await expect(page.locator('main h1')).toHaveText('Another heading', { timeout: 1_000 })
  })
}
