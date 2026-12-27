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

test('answers to requests of a worker', async ({ page }) => {
  await page.goto('/account.html')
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
  await page.goto('/account.html')
  await page.evaluate(() => { history.pushState(0, '', '/moved'); document.body.insertAdjacentHTML('beforeend', '<div role="cell" style="display:contents"><div>Open it</div></div>') })
  expect(new URL(page.url()).pathname).toBe('/moved')
  await page.evaluate(() => { document.querySelector('[role=cell]')!.addEventListener('click', () => { location.hash = 'open' }) })
  await page.getByRole('cell').click()
  expect(new URL(page.url()).hash).toBe('#open')
})

test('text from an input method, and compressed streams', async ({ page }) => {
  await page.evaluate(() => { document.body.insertAdjacentHTML('beforeend', '<input id=typed value=ab>'); const i = document.querySelector<HTMLInputElement>('#typed')!; i.focus(); i.setSelectionRange(1, 1) })
  const cdp = await page.context().newCDPSession(page)
  await cdp.send('Input.imeSetComposition', { text: 'す', selectionStart: 1, selectionEnd: 1 })
  await expect(page.locator('#typed')).toHaveValue('aすb')
  await cdp.send('Input.insertText', { text: '寿司' })
  await expect(page.locator('#typed')).toHaveValue('a寿司b')
  const said = await page.evaluate(async () => {
    const pack = new Response(new Blob(['abcabcabc']).stream().pipeThrough(new CompressionStream('deflate')))
    const bytes = new Uint8Array(await pack.arrayBuffer())
    return [[...bytes].join(), await new Response(new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate'))).text()]
  })
  expect(said).toEqual(['120,156,75,76,74,78,4,35,0,17,61,3,115', 'abcabcabc'])
})

test('a picture from the clipboard comes with a paste', async ({ page, context }) => {
  await context.grantPermissions(['clipboard-read', 'clipboard-write'])
  await page.goto('/account.html')
  const pasted = page.evaluate(async () => {
    const canvas = document.createElement('canvas')
    const png = await new Promise<Blob>((done) => canvas.toBlob((b) => done(b!)))
    await navigator.clipboard.write([new ClipboardItem({ 'image/png': png, 'text/plain': new Blob(['Caption'], { type: 'text/plain' }) })])
    document.body.dataset.ready = ''
    return new Promise((done) => document.addEventListener('paste', (e) => {
      const d = e.clipboardData!
      done([[...d.types], d.files[0]?.name, d.files[0]?.type])
    }))
  })
  await page.locator('body[data-ready]').waitFor()
  await page.keyboard.press('Meta+v')
  expect(await pasted).toEqual([['text/plain', 'Files'], 'image.png', 'image/png'])
})

test('focus goes at once with the attribute that allowed it, and later with everything else', async ({ page }) => {
  await page.goto('/account.html')
  const said = await page.evaluate(async () => {
    const after = async (change: (b: HTMLButtonElement) => void) => {
      document.body.insertAdjacentHTML('beforeend', '<button tabindex=0>x</button>')
      const b = document.body.lastElementChild as HTMLButtonElement
      const log: string[] = []
      b.focus()
      b.addEventListener('blur', () => log.push('blur'))
      change(b)
      log.push(document.activeElement === b ? 'has it' : 'lost it')
      await new Promise((done) => requestAnimationFrame(() => setTimeout(done, 20)))
      const said = log.join()
      b.remove()
      return said
    }
    return [
      await after((b) => { b.disabled = true }), await after((b) => { b.removeAttribute('tabindex') }), await after((b) => { b.hidden = true }),
      await after((b) => { b.disabled = true; b.removeAttribute('tabindex') }), await after((b) => { b.disabled = true; b.setAttribute('tabindex', '-1') }),
    ]
  })
  expect(said).toEqual(['has it,blur', 'has it', 'blur,lost it', 'blur,lost it', 'blur,lost it'])
})

test('an init script finds a new window as it made it, with what the opener put there', async ({ page, context }) => {
  await context.addInitScript(() => {
    const w = window as any
    w.times = (w.times ?? 0) + 1
    addEventListener('load', () => { w.loads = (w.loads ?? 0) + 1 })
  })
  await page.goto('/tools.html')
  const [popup] = await Promise.all([context.waitForEvent('page'), page.evaluate(() => { (window.open('/tools.html') as any).given = 'by the opener' })])
  await popup.waitForURL('**/tools.html')
  await popup.waitForLoadState()
  await expect.poll(() => popup.evaluate(() => [(window as any).times, (window as any).loads, (window as any).given])).toEqual([1, 1, 'by the opener'])
})
