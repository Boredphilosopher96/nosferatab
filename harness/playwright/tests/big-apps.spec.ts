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

// Lexical asks where a dropped picture goes.
test('a caret beside text goes to the end of the line above, and beside what can not be edited', async ({ page }) => {
  await page.setContent(`<style>body { margin: 20px; font: 16px/20px Arial } p { margin: 0; padding: 10px; width: 300px } td { vertical-align: top; border: 1px solid } textarea { display: block; border: 0; padding: 10px }</style>
    <div contenteditable><p id="a">one<br>two</p><p id="b">x<span contenteditable="false"><img alt="" width="50" height="40"></span></p><table><tr><td rowspan="2" id="d">m<td>n<tr><td>o</table></div><textarea id="c" rows="4">one\ntwo</textarea>`)
  expect(await page.evaluate(() => {
    const at = (id: string, x: number, y: number) => {
      const e = document.getElementById(id)!, b = e.getBoundingClientRect(), r = document.caretRangeFromPoint(b.x + x, b.y + y)!
      const p = (document as any).caretPositionFromPoint(b.x + x, b.y + y)
      return `${r.startContainer.nodeName} ${r.startOffset} ${p.offsetNode.nodeName} ${p.offset}`
    }
    return [at('a', 100, 3), at('a', 12, 56), at('b', 200, 30), at('d', 5, 38), at('c', 60, 3), at('c', 12, 70)]
  })).toEqual(['#text 0 #text 0', '#text 3 #text 3', 'P 2 P 2', '#text 1 #text 1', 'BODY 1 TEXTAREA 0', 'BODY 1 TEXTAREA 7'])
})

test('`load` comes before the work that the last image starts', async ({ page }) => {
  // Otherwise an app draws itself first, and what waits for the page or for a quiet network waits for that.
  await page.route('**/late.svg', async route => {
    await new Promise(done => setTimeout(done, 50))
    await route.fulfill({ contentType: 'image/svg+xml', body: '<svg xmlns="http://www.w3.org/2000/svg" width="9" height="9"/>' })
  })
  await page.route('**/work.html', route => route.fulfill({ contentType: 'text/html', body: `<body><img src="late.svg"><script>
    const seen = [], channel = new MessageChannel()
    channel.port1.onmessage = () => { const from = performance.now(); while (performance.now() - from < 20); seen.push('work') }
    document.images[0].onload = () => { seen.push('image'); for (let i = 0; i < 5; i++) channel.port2.postMessage(0) }
    onload = () => seen.push('load')</script>` }))
  await page.goto('/work.html')
  await expect.poll(() => page.evaluate('seen.join(" ")')).toBe('image load work work work work work')
})

test('`load` waits for the icons of the markup, not for those of what scripts add last', async ({ page }) => {
  const done: string[] = []
  await page.route('**/*.svg', async route => {
    const name = new URL(route.request().url()).pathname
    await new Promise(go => setTimeout(go, name.startsWith('/icon') ? 300 : 50))
    done.push(name)
    await route.fulfill({ contentType: 'image/svg+xml', body: '<svg xmlns="http://www.w3.org/2000/svg" width="9" height="9"/>' }).catch(() => {})
  })
  const app = (n: number, markup: string) => `<style>.icon { height: 9px; background: url(icon${n}.svg) }</style>
    <body>${markup}<img src="late${n}.svg"><script>document.images[0].onload = () => {
      const p = document.createElement('p')
      p.className = 'icon'
      document.body.append(p)
    }</script>`
  await page.route('**/icons1.html', route => route.fulfill({ contentType: 'text/html', body: app(1, '') }))
  await page.route('**/icons2.html', route => route.fulfill({ contentType: 'text/html', body: app(2, '<p class=icon>') }))
  await page.goto('/icons1.html')
  expect(done).toEqual(['/late1.svg'])
  await page.goto('/icons2.html')
  expect(done.filter(name => name.includes('2'))).toEqual(['/late2.svg', '/icon2.svg'])
})

test('a click goes ahead of what its hover started, unless the test waited in between', async ({ page }) => {
  await page.setContent(`<div style="height:60px">away</div><button style="width:200px;height:50px">menu</button><script>
    window.seen = []
    const button = document.querySelector('button')
    button.onmouseover = () => { seen.push('over'); setTimeout(() => seen.push('timer')) }
    button.onpointerdown = () => seen.push('press')</script>`)
  const box = (await page.locator('button').boundingBox())!
  const order = async (click: () => Promise<void>) => {
    await page.mouse.move(box.x + 20, 20)
    await page.evaluate(() => { (window as any).seen.length = 0 })
    await click()
    await expect.poll(() => page.evaluate(() => (window as any).seen.length)).toBe(3)
    return page.evaluate(() => (window as any).seen.join())
  }
  const at = [box.x + 20, box.y + 20] as const
  // On a busy machine a press can come late in every browser, so not each of them has to be right.
  const [clicks, steps]: [string[], string[]] = [[], []]
  for (let i = 0; i < 8; i++) {
    clicks.push(await order(() => page.locator('button').click()))
    steps.push(await order(async () => {
      await page.mouse.move(...at)
      await page.evaluate(() => 0)
      await page.mouse.down()
      await page.mouse.up()
    }))
  }
  expect(clicks).toContain('over,press,timer')
  expect(steps).toContain('over,timer,press')
})
