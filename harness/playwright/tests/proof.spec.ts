// The fixture is the one that docs/agent-surface.md gives people for recordings in pull requests.
import { expect, test as base } from '@playwright/test'

const test = base.extend({
  page: async ({ page }, use, info) => {
    const path = info.outputPath('proof.mp4')
    const session: any = await page.context().newCDPSession(page)
    // Another browser doesn't know the method: the test runs there without a recording.
    const records = await session.send('Nosferatab.startVideo', { path }).then(() => true, (e: Error) => {
      if (e.message.includes("wasn't found")) return false
      throw e
    })
    await use(page)
    if (!records) return
    await session.send('Nosferatab.stopVideo')
    await info.attach('proof', { path, contentType: 'video/mp4' })
  },
})

test('a recording as proof', async ({ page }) => {
  await page.goto('/')
  await page.mouse.wheel(0, 200)
  await expect(page.locator('body')).toBeVisible()
})
