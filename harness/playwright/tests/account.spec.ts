import http from 'node:http'
import type { AddressInfo } from 'node:net'
import { test, expect } from '@playwright/test'

test.describe('signed out', () => {
  test('refuses a wrong password', async ({ page }) => {
    await page.goto('/login.html')
    await page.getByLabel('Name').fill('Ada')
    await page.getByLabel('Password').fill('guess')
    await page.getByRole('button', { name: 'Sign in' }).click()
    await expect(page.getByRole('alert')).toBeVisible()
    await expect(page).toHaveURL(/wrong/)
  })

  test('signs in and keeps the state', async ({ page, context, browser }, info) => {
    await page.goto('/login.html')
    await page.getByLabel('Name').pressSequentially('Ada Löv')
    await page.getByLabel('Name').press('Tab')
    await expect(page.getByLabel('Password')).toBeFocused()
    await page.keyboard.type('made-up')
    await page.getByLabel('Stay signed in').check()
    await expect(page.getByLabel('Stay signed in')).toBeChecked()
    await page.keyboard.press('Enter')
    await expect(page.getByRole('heading')).toHaveText('Hello Ada Löv')
    const file = info.outputPath('state.json')
    await context.storageState({ path: file })
    const other = await browser.newContext({ storageState: file })
    const again = await other.newPage()
    await again.goto('/account.html')
    await expect(again.getByRole('heading')).toHaveText('Hello Ada Löv')
    await other.close()
  })
})

test('a cookie set by the test', async ({ page, context, baseURL }) => {
  await context.addCookies([{ name: 'user', value: 'Bob', url: baseURL }])
  await page.goto('/account.html')
  await expect(page.locator('h1')).toHaveText('Hello Bob')
  await context.clearCookies()
  await page.reload()
  await expect(page.locator('h1')).toHaveText('Please sign in')
})

test('asks the server without a page', async ({ request }) => {
  const r = await request.get('/api/goods?q=tea')
  expect(r.ok()).toBeTruthy()
  expect(await r.json()).toEqual([{ id: 3, name: 'Tea pot', price: 1239.99 }])
})

test.describe('a server that asks for a password', () => {
  test.use({ httpCredentials: { username: 'ann', password: 'made-up' } })

  test('gets it', async ({ page, browser }) => {
    const r = await page.goto('/private/')
    expect(r!.status()).toBe(200)
    await expect(page.getByRole('heading')).toHaveText('Welcome Ann')
    expect(await page.evaluate(async () => (await fetch('/private/data')).status)).toBe(200)
    await page.route('**/private/mocked', (route) => route.fulfill({ body: 'mocked' }))
    expect(await page.evaluate(async () => (await fetch('/private/mocked')).text())).toBe('mocked')

    const wrong = await browser.newContext({ httpCredentials: { username: 'ann', password: 'guess' } })
    const other = await wrong.newPage()
    expect((await other.goto('/private/'))!.status()).toBe(401)
    await expect(other.getByRole('heading')).toHaveText('Not for you')
    await wrong.close()
    const none = await browser.newContext({ httpCredentials: undefined })
    expect((await (await none.newPage()).goto('/private/'))!.status()).toBe(401)
    await none.close()
  })
})

test('going back brings the state of the page', async ({ page }) => {
  await page.goto('/login.html')
  await page.evaluate(() => history.pushState({ step: 2 }, '', '/login.html?step=2'))
  await page.goto('/account.html')
  await page.goBack()
  await expect(page).toHaveURL('/login.html?step=2')
  expect(await page.evaluate(() => history.state)).toEqual({ step: 2 })
  await page.goForward()
  await expect(page).toHaveURL('/account.html')
})

test('goes through a proxy that wants a password, but not for the hosts it names', async ({ browser, baseURL }) => {
  const asked: string[] = []
  const proxy = http.createServer((req, res) => {
    asked.push(`${req.url} ${req.headers['proxy-authorization'] ?? '-'}`)
    if (!req.headers['proxy-authorization']) res.writeHead(407, { 'Proxy-Authenticate': 'Basic realm="door"' }).end()
    else res.setHeader('Content-Type', 'text/html').end('<h1>By proxy</h1>')
  })
  await new Promise<void>((done) => proxy.listen(0, '127.0.0.1', done))
  const server = `127.0.0.1:${(proxy.address() as AddressInfo).port}`
  const context = await browser.newContext({ proxy: { server, bypass: new URL(baseURL!).hostname, username: 'ann', password: 'p' } })
  const page = await context.newPage()
  await page.goto('http://nowhere.test/a')
  await expect(page.locator('h1')).toHaveText('By proxy')
  expect(asked).toEqual(['http://nowhere.test/a -', 'http://nowhere.test/a Basic YW5uOnA='])
  await page.goto(`${baseURL}/login.html`)
  await expect(page.getByLabel('Name')).toBeVisible()
  expect(asked.filter((a) => a.includes('login'))).toEqual([])
  await context.close()
  proxy.close()
})
