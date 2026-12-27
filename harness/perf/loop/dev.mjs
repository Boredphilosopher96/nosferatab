// What an agent does while it develops: changes a file and looks at the page, many times. Started by measure.mjs.
//
//   node dev.mjs URL SOURCE_FOLDER     with $BROWSER, or $CDP and $ROOT, the process, for a browser that only takes connections
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { chromium, expect } from '@playwright/test'
import { listen, median } from './vite.mjs'

const [url, source] = process.argv.slice(2)
const times = {}, problems = {}
const step = async (name, f) => {
  if (problems[name]) return
  const t = performance.now()
  try { await f(); (times[name] ??= []).push(performance.now() - t) } catch (e) { problems[name] = e.message.split('\n')[0].slice(0, 160) }
}
// An editor saves at some time after the last update. Vite drops a change that comes within 50 ms of the last one, or while it handles one.
const pause = () => new Promise((r) => { setTimeout(r, 150) })
const change = (file, f) => { const at = path.join(source, file); fs.writeFileSync(at, f(fs.readFileSync(at, 'utf8'))) }
const open = () => (process.env.CDP ? chromium.connectOverCDP(process.env.CDP) : chromium.launch({ executablePath: process.env.BROWSER }))
const enter = async (b) => {
  const c = await b.newContext({ viewport: { width: 1280, height: 720 } }), page = await c.newPage()
  page.setDefaultTimeout(10_000)
  await page.goto(`${url}/login`)
  await page.getByLabel('Email').fill('tester@example.com')
  await page.getByLabel('Password').fill('made-up-password')
  await page.getByRole('button', { name: 'Sign in' }).click()
  await page.getByText('tester@example.com').waitFor()
  return page
}
const wait = (page, text) => page.getByRole('heading', { name: text, exact: true }).waitFor({ timeout: 5_000 })

{ const b = await open(); await step('warm up', () => enter(b)); await b.close() }
const b = await open()
let page
await step('sign in on the dev server', async () => { page = await enter(b) })
if (page) {
  const seen = []
  page.on('console', (m) => seen.push(m.text()))
  await step('open a page', async () => { await page.goto(`${url}/settings`); await wait(page, 'Settings') })
  let title = 'Settings'
  const rename = (to) => { change('Settings.jsx', (s) => s.replace(`<h1>${title}</h1>`, `<h1>${to}</h1>`)); title = to }
  for (let i = 1; i <= 8; i++) {
    await pause()
    await step('change a component until it shows', async () => { rename(`Settings ${i}`); await wait(page, title) })
    await step('check: two clicks, a text, a style', async () => {
      await page.getByRole('tab', { name: 'Appearance' }).click()
      await expect(page.getByText('Dark mode')).toBeVisible()
      await expect(page.locator('.tabs')).toHaveCSS('display', 'flex')
      await page.getByRole('tab', { name: 'Profile' }).click()
      await expect(page.getByLabel('Name')).toBeVisible()
    })
    await step('take a screenshot', () => page.screenshot())
  }
  // Playwright looks again after 20, 50, 100 and 100 ms, so what shows after 71 ms is seen after 170. Here the
  // page tells when it is there. Vite's own share, from the change to its message, is a row of its own.
  const vite = await listen(url)
  const tells = async (name, act, look, arg) => {
    const there = page.evaluate(([f, a]) => new Promise((r) => {
      const is = (0, eval)(f), o = new MutationObserver(() => { if (is(a)) { o.disconnect(); r() } })
      o.observe(document, { childList: true, characterData: true, subtree: true })
    }), [`(${look})`, arg])
    await page.evaluate(() => 0)
    const from = performance.now()
    act()
    const told = await vite.next()
    await there
    ;(times['Vite notices a changed file'] ??= []).push(told - from)
    ;(times[`${name}, from Vite's message until the page has it`] ??= []).push(performance.now() - told)
  }
  let size = 24
  for (let i = 1; i <= 20; i++) await pause(), await tells('change a component', () => rename(`Settings again ${i}`), (t) => document.querySelector('h1').textContent === t, `Settings again ${i}`)
  const resize = () => change('style.css', (s) => s.replace(/h1 \{ font-size: \d+px/, `h1 { font-size: ${++size}px`))
  for (let i = 1; i <= 8; i++) await pause(), await step('change the style sheet until Playwright sees it', async () => {
    resize()
    await expect(page.locator('h1')).toHaveCSS('font-size', `${size}px`, { timeout: 5_000 })
  })
  for (let i = 1; i <= 20; i++) await pause(), await tells('change the style sheet', resize, (px) => getComputedStyle(document.querySelector('h1')).fontSize === px, `${size + 1}px`)
  let told = null
  const note = async (what) => {
    const now = performance.now()
    ;(times[`change that reloads the page, from Vite's message until ${what}`] ??= []).push(now - await told)
  }
  await page.addInitScript(() => new MutationObserver((_, o) => { if (document.querySelector('h1')) { o.disconnect(); console.log('there is a heading') } }).observe(document, { childList: true, subtree: true })).catch(() => {})
  page.on('request', (r) => { if (told && r.isNavigationRequest()) note('it asks for the page').catch(() => {}) })
  page.on('console', (m) => { if (told && m.text() === 'there is a heading') note('the page has it').catch(() => {}) })
  for (let i = 1; i <= 12; i++) await pause(), await step('change that reloads the page until Playwright sees it', async () => {
    await page.evaluate(() => { window.isOld = true })
    told = vite.next()
    told.catch(() => {})
    change('main.jsx', (s) => `${s}\n`)
    await page.waitForFunction(() => !window.isOld && document.querySelector('h1'), null, { timeout: 5_000 })
    await wait(page, title)
  })
  told = null
  vite.close()
  await pause()
  await step('see a script error in the console', async () => {
    change('Settings.jsx', (s) => s.replace('return (', 'console.error("broken on purpose"); return ('))
    await expect.poll(() => seen.some((t) => t.includes('broken on purpose')), { timeout: 5_000 }).toBe(true)
  })
}
// At rest: a page is open and nobody asks anything.
await new Promise((r) => { setTimeout(r, 3000) })
const { WHO, ROOT = process.pid, BROWSER } = process.env
times['memory of the browser at rest, MB'] = [JSON.parse(spawnSync(WHO, [ROOT, BROWSER, '0', 'memory'], { encoding: 'utf8' }).stdout).peakMB.browser]
const state = page && await page.context().storageState().catch(() => undefined)
await b.close().catch(() => {})
// Agents mostly start a script of their own for each look.
for (let i = 0; i < 5; i++) await step('new browser, open a page, take a screenshot, close', async () => {
  const n = await open(), p = await (await n.newContext({ storageState: state, viewport: { width: 1280, height: 720 } })).newPage()
  await p.goto(`${url}/orders`)
  await p.getByText('240 orders').waitFor({ timeout: 5_000 })
  await p.screenshot()
  await n.close()
})
delete times['warm up']
fs.writeSync(1, JSON.stringify({ times: Object.fromEntries(Object.entries(times).map(([k, v]) => [k, median(v)])), problems }))
process.exit(0)
