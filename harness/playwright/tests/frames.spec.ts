import { test, expect } from '@playwright/test'

test('pays in a frame', async ({ page }) => {
  await page.goto('/checkout.html')
  const card = page.frameLocator('#card')
  await card.getByLabel('Number').fill('4111 1111 1111 1234')
  await expect(card.getByLabel('Number')).toBeFocused()
  await card.getByLabel('Kind').selectOption('Master')
  await card.getByRole('button', { name: 'Pay' }).click()
  await expect(page.getByRole('status')).toHaveText('Paid with Master 1234, says 127.0.0.1')
  const help = card.frameLocator('iframe[title=Help]').getByRole('button')
  await help.click()
  await expect(help).toHaveText('Helped')
})

test('pays in a frame of another site', async ({ page, baseURL }) => {
  await page.goto('/checkout.html')
  const other = `${baseURL!.replace('127.0.0.1', 'localhost')}/card.html`
  await page.locator('#card').evaluate((e: HTMLIFrameElement, url) => { e.src = url }, other)
  const frame = page.frame({ url: /localhost/ }) ?? await page.waitForEvent('framenavigated', (f) => f.url() === other)
  await frame.getByLabel('Number').pressSequentially('5678')
  await page.keyboard.press('Enter')
  await expect(page.getByRole('status')).toHaveText('Paid with Visa 5678, says localhost')
  expect(await frame.evaluate(() => location.origin)).toBe(new URL(other).origin)
  expect(frame.name()).toBe('card')
})

test('knows its frames', async ({ page }) => {
  const events: string[] = []
  const name = (f: any) => f.name() || (f.parentFrame() ? 'unnamed' : 'main')
  page.on('frameattached', (f) => events.push(`+${name(f)}`))
  page.on('framedetached', (f) => events.push(`-${name(f)}`))
  await page.goto('/checkout.html')
  const tree = (f: any): any => [name(f), new URL(f.url()).href.split('/').pop(), ...f.childFrames().map(tree)]
  expect(tree(page.mainFrame())).toEqual(['main', 'checkout.html', ['card', 'card.html', ['unnamed', 'about:srcdoc']]])
  const card = page.frame('card')!
  expect(card.parentFrame()).toBe(page.mainFrame())
  expect(await card.title()).toBe('Card')
  const element = await card.frameElement()
  expect(await element.getAttribute('title')).toBe('Card')
  expect(await element.contentFrame()).toBe(card)
  expect(await element.ownerFrame()).toBe(page.mainFrame())
  expect(await (await card.$('button'))!.ownerFrame()).toBe(card)
  const r = await card.goto('/login.html')
  expect(r!.status()).toBe(200)
  expect(r!.frame()).toBe(card)
  expect(card.childFrames()).toHaveLength(0)
  await expect(card.getByRole('heading')).toBeVisible()
  await card.evaluate(() => { location.hash = 'here' })
  await card.waitForURL('**/login.html#here')
  await card.setContent('<p>By the test')
  await expect(card.locator('p')).toHaveText('By the test')
  await page.evaluate(() => {
    document.querySelector('#card')!.remove()
    document.body.append(Object.assign(document.createElement('iframe'), { name: 'late' }))
  })
  await expect.poll(() => page.frames().map(name)).toEqual(['main', 'late'])
  expect(card.isDetached()).toBe(true)
  expect(await page.frame('late')!.evaluate(() => [location.href, innerWidth])).toEqual(['about:blank', 300])
  await page.reload()
  await expect.poll(() => page.frames().map(name)).toEqual(['main', 'card', 'unnamed'])
  expect(events.slice(0, 3)).toEqual(['+unnamed', '+unnamed', '-unnamed'])
})

test('scripts and requests of frames', async ({ page }) => {
  await page.addInitScript(() => { (window as any).early = [location.pathname, document.body === null] })
  const calls: string[] = []
  await page.exposeBinding('tell', ({ frame }, word: string) => { calls.push(`${frame.name()} ${word}`) })
  const asked = new Map<string, any>()
  page.on('request', (r) => asked.set(new URL(r.url()).pathname, r.frame()))
  page.on('console', (m) => calls.push(`logs ${m.text()}`))
  page.on('pageerror', (e) => calls.push(`error ${e.message}`))
  await page.goto('/checkout.html')
  const card = page.frame('card')!
  expect(await card.evaluate(() => (window as any).early)).toEqual(['/card.html', true])
  expect(asked.get('/card.html')).toBe(card)
  await card.evaluate(async () => {
    await (window as any).tell('hello')
    console.log('from', 'inside')
    await fetch('/api/goods?in=frame')
    setTimeout(() => { throw new Error('broken') })
  })
  await expect.poll(() => calls).toEqual(['card hello', 'logs from inside', 'error broken'])
  expect(asked.get('/api/goods')).toBe(card)
  await page.route('**/api/goods*', (route) => route.fulfill({ body: `for ${route.request().frame().name()}` }))
  expect(await card.evaluate(async () => (await fetch('/api/goods')).text())).toBe('for card')
})

test('measures and shows what is in a frame', async ({ page }) => {
  await page.goto('/checkout.html')
  const button = page.frameLocator('#card').getByRole('button', { name: 'Pay' })
  await button.scrollIntoViewIfNeeded()
  const outer = (await page.locator('#card').boundingBox())!
  const box = (await button.boundingBox())!
  expect(box.x).toBeGreaterThan(outer.x)
  expect(box.y).toBeGreaterThan(outer.y)
  expect(box.y + box.height).toBeLessThan(outer.y + outer.height)
  const picture = await button.screenshot()
  expect(picture.readUInt32BE(16)).toBe(Math.ceil(box.x + box.width) - Math.floor(box.x))
  await button.hover()
  expect(await button.evaluate((e) => e.matches(':hover'))).toBe(true)
  const words = page.frameLocator('#card').getByText('Your data is safe.')
  await expect(words).toBeInViewport({ ratio: 0.5 })
  await expect(words).not.toBeInViewport({ ratio: 0.6 })
})

test('lays out a frameset', async ({ page }) => {
  await page.setViewportSize({ width: 806, height: 606 })
  const html = '<frameset cols="200,*"><frame name="list" srcdoc=""><frameset rows="25%,3*" border="2"><frame name="top"><frame name="body"></frameset></frameset>'
  await page.setContent(html)
  const boxes = await page.evaluate(() => [...document.querySelectorAll('frame')].map((f) => {
    const r = f.getBoundingClientRect()
    return [r.x, r.y, r.width, r.height]
  }))
  expect(boxes).toEqual([[0, 0, 200, 606], [206, 0, 600, 151], [206, 153, 600, 453]])
  expect(page.frames().map((f) => f.name())).toEqual(['', 'list', 'top', 'body'])
  await page.frame('body')!.setContent('<button onclick="parent.frames[0].document.body.textContent = innerWidth">Go</button>')
  await page.frame('body')!.getByRole('button').click()
  await expect(page.frame('list')!.locator('body')).toHaveText('600')
})

// Each used to have a beat of its own, and a page's observer heard late of what is in its frame.
test('a page and the document in its frame are drawn together', async ({ page }) => {
  await page.goto('/account.html')
  const together = await page.evaluate(async () => {
    const f = document.createElement('iframe')
    f.src = '/card.html'
    const loaded = new Promise((done) => { f.onload = done })
    document.body.append(f)
    await loaded
    // No task runs between the callbacks of one frame, however busy the machine is. A clock would see them apart.
    const { port1, port2 } = new MessageChannel()
    let drawn = ''
    let together = 0
    port1.onmessage = () => { drawn = '' }
    const draw = (w: Window, name: string) => new Promise<void>((done) => {
      let left = 21
      const next = () => {
        if (drawn && drawn !== name) together++
        drawn = name
        port2.postMessage(0)
        if (--left) w.requestAnimationFrame(next); else done()
      }
      w.requestAnimationFrame(next)
    })
    await Promise.all([draw(window, 'page'), draw(f.contentWindow!, 'frame')])
    return together
  })
  // With beats of their own hardly any are. A busy machine may still part a few.
  expect(together).toBeGreaterThan(10)
})
