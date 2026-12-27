import { test, expect, type Page } from '@playwright/test'

const register = async (page: Page) => {
  await page.goto('/account.html')
  await page.evaluate(async () => {
    const controlled = new Promise((done) => { navigator.serviceWorker.oncontrollerchange = done })
    await navigator.serviceWorker.register('/worker.js')
    await controlled
  })
}

test('a service worker can be found and asked', async ({ page, context }) => {
  const [worker] = await Promise.all([context.waitForEvent('serviceworker'), register(page)])
  expect(new URL(worker.url()).pathname).toBe('/worker.js')
  expect(context.serviceWorkers()).toEqual([worker])
  expect(await worker.evaluate(() => (self as any).greeting)).toBe('hello from the server')
  expect(await page.evaluate(async () => (await fetch('/greeting')).text())).toBe('hello from the server')
  // It hears which client a frame's page becomes.
  await page.evaluate(() => { document.body.append(Object.assign(document.createElement('iframe'), { src: '/account.html', name: 'inner' })) })
  await expect(page.frameLocator('[name=inner]').locator('p')).toHaveText('known')
})

test('a script routes what a service worker asks for', async ({ page, context }) => {
  await context.route('**/part.js', (route) => route.fulfill({ contentType: 'text/javascript', body: 'self.greeting = "hello from the route"' }))
  await context.route('**/from-worker', (route) => route.fulfill({ body: route.request().serviceWorker() ? 'the worker asked' : 'the page asked' }))
  await register(page)
  expect(await page.evaluate(async () => [await (await fetch('/greeting')).text(), await (await fetch('/passed')).text()])).toEqual(['hello from the route', 'the worker asked'])
})

test('going back to an entry with the same address', async ({ page }) => {
  await page.goto('/account.html')
  await page.evaluate(() => { history.replaceState(1, ''); history.pushState(2, ''); history.pushState(3, '') })
  await page.goBack()
  expect(await page.evaluate(() => history.state)).toBe(2)
  await page.goForward()
  expect(await page.evaluate(() => history.state)).toBe(3)
})

test('a style sheet tells of its load before a module that came with it runs', async ({ page, context }) => {
  const long = Array.from({ length: 4000 }, (_, i) => `export const f${i} = () => ${i}`).join('\n')
  await context.route('**/long.js', (route) => route.fulfill({ contentType: 'text/javascript', body: `import '/other.js'\n${long}` }))
  await context.route('**/other.js', (route) => new Promise((done) => setTimeout(done, 100)).then(() => route.fulfill({ contentType: 'text/javascript', body: '' })))
  await context.route('**/some.css', (route) => route.fulfill({ contentType: 'text/css', body: 'p { color: red }' }))
  await page.goto('/account.html')
  expect(await page.evaluate(async () => {
    const told: string[] = []
    const link = Object.assign(document.createElement('link'), { rel: 'stylesheet', href: '/some.css', onload: () => told.push('sheet') })
    document.head.append(link)
    const url = '/long.js'
    await import(url)
    return [...told, 'module']
  })).toEqual(['sheet', 'module'])
})

test('what a service worker logs stays in its context', async ({ browser, baseURL }) => {
  const heard: string[] = []
  for (const name of ['first', 'second']) {
    const context = await browser.newContext({ baseURL })
    context.on('console', (message) => heard.push(`${name} hears ${message.text()}`))
    const page = await context.newPage()
    const [worker] = await Promise.all([context.waitForEvent('serviceworker'), register(page)])
    const said = context.waitForEvent('console', (message) => message.text() === `from ${name}`)
    await worker.evaluate((text) => console.log(text), `from ${name}`)
    await said
    await context.close()
  }
  expect(heard).toEqual(['first hears from first', 'second hears from second'])
})

test('a module that is here comes before a timer', async ({ page, context }) => {
  await context.route('**/here.js', (route) => route.fulfill({ contentType: 'text/javascript', body: '' }))
  await page.goto('/account.html')
  expect(await page.evaluate(async () => {
    const told: string[] = [], url = '/here.js'
    await import(url)
    await new Promise<void>((done) => {
      import(url).then(() => told.push('module'))
      setTimeout(() => { told.push('timer'); done() }, 0)
    })
    return told
  })).toEqual(['module', 'timer'])
})

test('a page makes up answers, piece by piece', async ({ page }) => {
  await page.goto('/account.html')
  const seen = await page.evaluate(async () => {
    const encoder = new TextEncoder(), log: string[] = []
    let next = () => {}
    const { serviceWorker } = navigator
    serviceWorker.onmessage = ({ data, ports }) => {
      const body = new ReadableStream({
        async start(c) {
          for (const piece of ['one', 'two']) {
            c.enqueue(encoder.encode(piece))
            if (data === '/pieces') await new Promise<void>((done) => { next = done })
          }
          if (data === '/pieces') c.close()
        },
        cancel() { log.push('cancelled') },
      })
      ports[0].postMessage(body, [body])
    }
    const controlled = new Promise((done) => { serviceWorker.oncontrollerchange = done })
    await serviceWorker.register('/faker.js')
    await controlled
    // The second piece comes only after the first was read.
    const reader = (await fetch('/pieces')).body!.getReader()
    for (let r; !(r = await reader.read()).done; next()) log.push(new TextDecoder().decode(r.value))
    const stop = new AbortController(), endless = (await fetch('/endless', { signal: stop.signal })).body!.getReader()
    await endless.read()
    stop.abort()
    while (!log.includes('cancelled')) await new Promise((done) => setTimeout(done, 10))
    const moved = await fetch('/old')
    return [...log, await moved.text(), String(moved.redirected)]
  })
  expect(seen).toEqual(['one', 'two', 'cancelled', 'made up', 'true'])
})

test('a promise that fails in a worker is an error of the page', async ({ page }) => {
  await page.goto('/account.html')
  const failed = page.waitForEvent('pageerror')
  await page.evaluate(() => { new Worker(URL.createObjectURL(new Blob(['Promise.reject(new Error("no one listens"))']))) })
  expect((await failed).message).toBe('no one listens')
})

test('a script decides, in its own time, about what a worker imports or asks for and waits', async ({ page }) => {
  const answer = (route, body) => new Promise((r) => { setTimeout(r, 50) }).then(() => route.fulfill({ contentType: 'text/javascript', body }));
  await page.route('**/worker-*', (route) => {
    const name = new URL(route.request().url()).pathname;
    if (name === '/worker-page') return route.fulfill({ contentType: 'text/html', body: '<script>said = []; new Worker("/worker-own.js").onmessage = (e) => said.push(e.data)</script>' });
    if (name === '/worker-own.js') return route.fulfill({ contentType: 'text/javascript', body: 'importScripts("/worker-part.js"); const x = new XMLHttpRequest(); x.open("GET", "/worker-data", false); x.send(); postMessage(part + x.responseText); try { importScripts("/worker-gone.js") } catch (e) { postMessage(e.name) }' });
    if (name === '/worker-part.js') return answer(route, 'part = "routed "');
    if (name === '/worker-data') return answer(route, 'data');
    return route.abort();
  });
  await page.goto('/worker-page');
  await expect.poll(() => page.evaluate('said')).toEqual(['routed data', 'NetworkError']);
});
