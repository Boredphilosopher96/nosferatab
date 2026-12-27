import { test, expect } from '@playwright/test'

// What broke in Grafana's own tests.

test('a base of the same address as the page stays when the page moves on', async ({ page }) => {
  await page.route('**/home/', r => r.fulfill({ contentType: 'text/html', body: '<!doctype html><base href="/home/">' }))
  await page.goto('/home/')
  expect(await page.evaluate(() => {
    history.pushState({}, '', '/home/d/one')
    const kept = document.baseURI
    document.querySelector('base')!.remove()
    return [kept, document.baseURI, new Request('x').url].map(u => new URL(u).pathname)
  })).toEqual(['/home/', '/home/d/one', '/home/d/x'])
})

test('an item that shows in a moved list is not scrolled to', async ({ page }) => {
  await page.setContent(`<!doctype html><body style="margin:0">
    <div style="position:absolute;transform:translate(400px,380px) scale(.5)">
      <div id=list style="height:200px;width:200px;overflow:auto">${'<div style="height:40px">x</div>'.repeat(30)}</div></div>`)
  const top = async (n: number) => {
    await page.locator('#list > div').nth(n).scrollIntoViewIfNeeded()
    return page.evaluate(() => document.getElementById('list')!.scrollTop)
  }
  expect(await top(1)).toBe(0)
  expect(await top(20)).toBe(720)
})

test('requests of a frame without an address are intercepted', async ({ page }) => {
  await page.route('**/inner.json', r => r.fulfill({ json: { from: 'route' } }))
  await page.goto('/login.html')
  expect(await page.evaluate(() => new Promise((done) => {
    onmessage = e => done(e.data)
    const f = document.createElement('iframe')
    f.srcdoc = '<script>fetch("/inner.json").then(r => r.json()).then(j => parent.postMessage(j.from, "*"), e => parent.postMessage(String(e), "*"))</script>'
    document.body.append(f)
  }))).toBe('route')
})

test('policies for media and trusted types', async ({ page }) => {
  await page.route('**/guarded', r => r.fulfill({
    contentType: 'text/html', headers: { 'content-security-policy': "media-src 'self'; trusted-types one" }, body: '<!doctype html><video></video>',
  }))
  await page.goto('/guarded')
  expect(await page.evaluate(async () => {
    const broken = new Promise<string>((done) => { document.addEventListener('securitypolicyviolation', e => done(e.effectiveDirective), { once: true }) })
    document.querySelector('video')!.src = 'https://other.test/a.mp4'
    const first = await broken
    const make = (name: string) => { try { (window as any).trustedTypes.createPolicy(name, {}); return 'made' } catch (e) { return (e as Error).name } }
    return [first, make('one'), make('one'), make('two')]
  })).toEqual(['media-src', 'made', 'TypeError', 'TypeError'])
})

// Superset saves a chart as a picture with a library that relies on both.
test('markup that a script has given its namespace is good XML, and a document has its own base', async ({ page }) => {
  await page.goto('/login.html')
  expect(await page.evaluate(() => {
    const name = 'http://www.w3.org/1999/xhtml', e = document.createElement('div')
    e.setAttribute('xmlns', name)
    const made = document.implementation.createHTMLDocument(), base = made.createElement('base'), a = made.createElement('a')
    a.href = 'z'
    const alone = a.href
    made.head.append(base)
    base.href = 'https://a.test/b/c.css'
    return [new XMLSerializer().serializeToString(e).replaceAll(name, 'N'), alone, a.href, a.pathname]
  })).toEqual(['<div xmlns="N"></div>', 'z', 'https://a.test/b/z', '/b/z'])
})

test('a picture of several megabytes can stand in its address', async ({ page }) => {
  expect(await page.evaluate(() => new Promise((done) => {
    const i = new Image()
    i.onload = () => done(i.naturalWidth)
    i.onerror = () => done('error')
    i.src = `data:image/svg+xml,<svg xmlns="http://www.w3.org/2000/svg" width="30" height="20">${'<!-- a lot -->'.repeat(300_000)}</svg>`
  }))).toBe(30)
})
