import { test, expect } from '@playwright/test'

// Lists and texts of more than 512 KB have memory of their own (program/large.c), and on their way to a driver they go
// through V8, the system's C++ library and ours. Each of these once ended the whole browser on macOS, or could have.
test('large answers reach the script whole', async ({ page }) => {
  expect(await page.evaluate(() => Array.from({ length: 60_000 }, (_, i) => ({ id: i, name: 'row ' + i })))).toEqual(Array.from({ length: 60_000 }, (_, i) => ({ id: i, name: 'row ' + i })))
  const numbers = await page.evaluate(() => Array.from({ length: 480_000 }, (_, i) => i / 8))
  expect([numbers.length, numbers[7], numbers.at(-1)]).toEqual([480_000, 0.875, 479_999 / 8])
  for (const piece of ['plain', 'é', '漢字', '😀', '"\\\n']) {
    const all = await page.evaluate(p => p.repeat(600_000), piece)
    expect(all === piece.repeat(600_000)).toBe(true)
  }
})

test('large values reach the page whole, and come back', async ({ page }) => {
  const rows = Array.from({ length: 40_000 }, (_, i) => ({ id: i, name: 'customer ' + i }))
  expect(await page.evaluate(r => [r.length, r.at(-1)!.name, JSON.stringify(r).length], rows)).toEqual([40_000, 'customer 39999', JSON.stringify(rows).length])
  let got = ''
  await page.exposeFunction('tell', (s: string) => { got = s; return s })
  expect(await page.evaluate(async () => (await (window as any).tell('ab'.repeat(1_000_000))).length)).toBe(2_000_000)
  expect(got.length).toBe(2_000_000)
  const said = page.waitForEvent('console')
  await page.evaluate(() => console.log('c'.repeat(1_500_000)))
  expect((await said).text().length).toBe(1_500_000)
})

test('large pages, pictures and network bodies', async ({ page }) => {
  const list = Array.from({ length: 30_000 }, (_, i) => `<li>entry ${i} é</li>`).join('')
  await page.route('**/big*', r => (r.request().url().endsWith('.json')
    ? r.fulfill({ json: { text: 'x'.repeat(3_000_000) } })
    : r.fulfill({ contentType: 'text/html; charset=utf-8', body: `<!doctype html><ul>${list}</ul><canvas width=1200 height=700></canvas>` })))
  await page.goto('http://large.test/big')
  expect(await page.content()).toContain('entry 29999 é')
  expect((await page.locator('ul').innerText()).split('\n').length).toBe(30_000)
  const answer = page.waitForResponse('**/big.json')
  expect(await page.evaluate(async () => (await (await fetch('/big.json')).json()).text.length)).toBe(3_000_000)
  expect((await (await answer).body()).length).toBeGreaterThan(3_000_000)
  expect(await page.evaluate(async () => {
    const back = await fetch('/big?post', { method: 'POST', body: 'y'.repeat(2_000_000) })
    return (await back.text()).length
  })).toBeGreaterThan(500_000)
  // Noise doesn't get smaller as PNG.
  await page.setContent('<style>body { margin: 0 }</style><canvas width=1200 height=700></canvas>')
  await page.evaluate(() => {
    const c = document.querySelector('canvas')!.getContext('2d')!, d = c.createImageData(1200, 700)
    for (let i = 0, x = 1; i < d.data.length; i++) d.data[i] = i % 4 === 3 ? 255 : (x = (x * 48271) % 2147483647) & 255
    c.putImageData(d, 0, 0)
  })
  await page.setViewportSize({ width: 1200, height: 700 })
  expect((await page.screenshot()).length).toBeGreaterThan(2_000_000)
  expect(await page.evaluate(() => document.querySelector('canvas')!.toDataURL().length)).toBeGreaterThan(2_500_000)
  await page.setContent(`<ul>${list}</ul>`)
  expect(await page.locator('li').count()).toBe(30_000)
})
