import fs from 'node:fs'
import { test, expect } from '@playwright/test'

test.beforeEach(async ({ page }) => { await page.goto('/tools.html') })

test('downloads', async ({ page }) => {
  const waiting = page.waitForEvent('download')
  await page.getByText('Download the report').click()
  const d = await waiting
  expect(d.suggestedFilename()).toBe('report.csv')
  expect(fs.readFileSync(await d.path(), 'utf8')).toContain('Red mug')
})

test('new tabs', async ({ page, context }) => {
  const opening = context.waitForEvent('page')
  await page.getByRole('link', { name: 'new tab' }).click()
  const tab = await opening
  await expect(tab).toHaveTitle('Sign in')
  await tab.close()
  expect(context.pages()).toHaveLength(1)
})

test('dialogs', async ({ page }) => {
  const words: string[] = []
  page.once('dialog', (d) => { words.push(d.message()); d.dismiss() })
  await page.getByRole('button', { name: 'Remove' }).click()
  await expect(page.locator('#removed')).toHaveText('Kept')
  page.once('dialog', (d) => d.accept())
  await page.getByRole('button', { name: 'Remove' }).click()
  await expect(page.locator('#removed')).toHaveText('Gone')
  expect(words).toEqual(['Really remove?'])
})

test('hover, keys, lists and files', async ({ page }) => {
  await expect(page.getByText('Ask us anything')).toBeHidden()
  await page.getByText('Help').hover()
  await expect(page.getByText('Ask us anything')).toBeVisible()
  await page.keyboard.press('Control+k')
  await expect(page.locator('#keys')).toHaveText('Palette open')
  await page.getByLabel('Color').selectOption({ label: 'Blue' })
  await expect(page.getByLabel('Color')).toHaveValue('b')
  await page.getByLabel('Note').fill('two\nlines')
  await expect(page.getByLabel('Note')).toHaveValue('two\nlines')
  await page.getByLabel('File').setInputFiles([
    { name: 'a.txt', mimeType: 'text/plain', buffer: Buffer.from('one') },
    { name: 'b.txt', mimeType: 'text/plain', buffer: Buffer.from('two') },
  ])
  await expect(page.locator('#files')).toHaveText('a.txt: one, b.txt: two')
})

test('an outline of the page', async ({ page }) => {
  await expect(page.getByRole('main')).toMatchAriaSnapshot(`
    - heading "Tools" [level=1]
    - paragraph:
      - link "Download the report"
  `)
})

test('logs and errors', async ({ page }) => {
  const seen: string[] = []
  page.on('console', (m) => seen.push(`${m.type()} ${m.text()}`))
  page.on('pageerror', (e) => seen.push(e.message))
  await page.reload()
  await page.evaluate(() => { setTimeout(() => { throw new Error('on purpose') }) })
  await expect.poll(() => seen).toEqual(['log tools ready', 'on purpose'])
})

test.describe('elsewhere', () => {
  test.use({ locale: 'de-DE', timezoneId: 'Asia/Tokyo', viewport: { width: 700, height: 500 }, deviceScaleFactor: 2, colorScheme: 'dark' })
  test('locale, time zone and size', async ({ page }) => {
    await expect(page.locator('#lang')).toHaveText('de-DE Asia/Tokyo 2 700x500')
    await expect(page.locator('#now')).toHaveText(/^\d+\.\d+\.\d{4}$/)
    expect(await page.evaluate(() => matchMedia('(prefers-color-scheme: dark)').matches)).toBe(true)
  })
})

test('time that the test sets', async ({ page }) => {
  await page.clock.install({ time: new Date('2024-02-03T10:00:00') })
  await page.reload()
  await expect(page.locator('#now')).toHaveText('2/3/2024')
  await page.evaluate(() => { setTimeout(() => { document.title = 'an hour later' }, 3_600_000) })
  await page.clock.fastForward('01:00:00')
  await expect(page).toHaveTitle('an hour later')
})

test('answers to requests of a worker', async ({ page }) => {
  const kinds: string[] = []
  await page.route('**/made-up/**', (route) => { kinds.push(route.request().resourceType()); return route.fulfill({ json: { from: 'the test' } }) })
  const said = await page.evaluate(() => new Promise((done) => {
    const code = `fetch('${location.origin}/made-up/a').then((r) => r.json()).then((v) => {
      const x = new XMLHttpRequest(); x.open('GET', '${location.origin}/made-up/b'); x.onload = () => postMessage([v.from, x.responseText]); x.send() })`
    new Worker(URL.createObjectURL(new Blob([code]))).onmessage = (e) => done(e.data)
  }))
  expect(said).toEqual(['the test', '{"from":"the test"}'])
  expect(kinds).toEqual(['fetch', 'xhr'])
})

test('the address right after a script changed it, and elements without a box', async ({ page }) => {
  await page.evaluate(() => { history.pushState(0, '', '/moved'); document.body.insertAdjacentHTML('beforeend', '<div role="cell" style="display:contents"><div>Open it</div></div>') })
  expect(new URL(page.url()).pathname).toBe('/moved')
  await page.evaluate(() => { document.querySelector('[role=cell]')!.addEventListener('click', () => { location.hash = 'open' }) })
  await page.getByRole('cell').click()
  expect(new URL(page.url()).hash).toBe('#open')
})
