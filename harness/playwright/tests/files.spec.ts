// Files that scripts get from a browser and give to it. On macOS the browser is in a sandbox, so each of
// these also asks whether it may write or read what Playwright wants.
import { expect, test } from '@playwright/test'
import fs from 'node:fs'
import path from 'node:path'

test('a download is saved, read and deleted', async ({ page }, info) => {
  await page.goto('/shop.html')
  await page.setContent(`<a id=link download="orders.csv" href="data:text/csv,a%2Cb">Export</a>
    <button onclick="const a = document.createElement('a'); a.download = 'orders.json'; a.href = window.URL.createObjectURL(new Blob(['x'.repeat(3e6)])); a.click()">All</button>`)
  const [small] = await Promise.all([page.waitForEvent('download'), page.click('#link')])
  expect(await small.failure()).toBe(null)
  expect(small.suggestedFilename()).toBe('orders.csv')
  expect(fs.readFileSync(await small.path(), 'utf8')).toBe('a,b')
  const copy = info.outputPath('copy.csv')
  await small.saveAs(copy)
  expect(fs.readFileSync(copy, 'utf8')).toBe('a,b')

  const [large] = await Promise.all([page.waitForEvent('download'), page.getByRole('button').click()])
  expect(large.suggestedFilename()).toBe('orders.json')
  const file = await large.path()
  expect(fs.statSync(file).size).toBe(3e6)
  await large.delete()
  expect(fs.existsSync(file)).toBe(false)

  // One that the server refuses begins, too.
  await page.setContent('<a download="gone.csv" href="/no-such-file">Gone</a>')
  const [gone] = await Promise.all([page.waitForEvent('download'), page.getByRole('link').click()])
  expect(gone.suggestedFilename()).toBe('gone.csv')
  expect(await gone.failure()).toBe('canceled')
})

test('what scripts save goes where they say', async ({ browser, baseURL }, info) => {
  const at = (name: string) => info.outputPath(name)
  const context = await browser.newContext({ baseURL, recordHar: { path: at('all.har') }, recordVideo: { dir: at('videos') } })
  await context.tracing.start({ screenshots: true, snapshots: true })
  const page = await context.newPage()
  await page.goto('/shop.html')
  await page.screenshot({ path: at('page.png') })
  await page.pdf({ path: at('page.pdf') })
  await context.storageState({ path: at('state.json') })
  await context.tracing.stop({ path: at('trace.zip') })
  await context.close()
  await page.video()!.saveAs(at('video.webm'))
  const sizes = ['all.har', 'page.png', 'page.pdf', 'state.json', 'trace.zip', 'video.webm'].map((name) => [name, fs.statSync(at(name)).size > 10])
  expect(sizes.filter(([, isThere]) => !isThere)).toEqual([])
})

test('a form takes a file by its path', async ({ page }, info) => {
  await page.goto('/shop.html')
  await page.setContent('<input type=file multiple>')
  // Playwright's own folder for results, and one of the project.
  const made = info.outputPath('made.txt')
  fs.writeFileSync(made, 'made')
  await page.setInputFiles('input', [made, path.join(import.meta.dirname, 'files.spec.ts')])
  const names = await page.evaluate(async () => {
    const files = [...document.querySelector('input')!.files!]
    return [files.map((f) => f.name), (await files[0].text())]
  })
  expect(names).toEqual([['made.txt', 'files.spec.ts'], 'made'])
})
