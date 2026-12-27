import fs from 'node:fs'
import { test as base, expect } from '@playwright/test'

export { expect }
export const test = base.extend({
  // Tests that run at once share the sign-in. The header gives each one its own orders.
  extraHTTPHeaders: async ({}, use, info) => use({ 'x-test-copy': `${info.testId}${info.retry}`.replace(/\W/g, '') }),
  // With PROOF, Nosferatab itself records every test as an MP4 file, for a pull request.
  // With SCRIPTS, notes the time that the app's own scripts took. It costs time itself, so that is a run of its own.
  page: async ({ page }, use, info) => {
    if (process.env.PROOF) {
      const path = info.outputPath('proof.mp4')
      const session = await page.context().newCDPSession(page)
      await session.send('Nosferatab.startVideo', { path })
      await use(page)
      await session.send('Nosferatab.stopVideo')
      return info.attach('proof', { path, contentType: 'video/mp4' })
    }
    if (!process.env.SCRIPTS) return use(page)
    const session = await page.context().newCDPSession(page)
    await session.send('Performance.enable', { timeDomain: 'threadTicks' })
    let last = {}
    const names = ['ScriptDuration', 'LayoutDuration', 'RecalcStyleDuration', 'TaskDuration']
    const look = async () => { last = Object.fromEntries((await session.send('Performance.getMetrics')).metrics.filter((m) => names.includes(m.name)).map((m) => [m.name, m.value * 1000])) }
    await use(page)
    await look().catch(() => {})
    fs.appendFileSync(process.env.SCRIPTS, `${JSON.stringify(last)}\n`)
  },
})
