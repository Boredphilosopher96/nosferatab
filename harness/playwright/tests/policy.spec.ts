import { test, expect } from '@playwright/test'

const page_with = (policy: string) => ({
  contentType: 'text/html', headers: { 'content-security-policy': policy },
  body: '<!doctype html><p id=t style="color:red">t</p><script>window.inline = 1</script><script nonce=n>window.named = 1; try { eval("1") } catch (e) { window.why = e.name }</script>'
})

test('a content security policy keeps scripts out and says so', async ({ page }) => {
  const said: string[] = []
  page.on('console', m => said.push(`${m.type()} ${m.text()}`))
  await page.route('**/guarded', r => r.fulfill(page_with("script-src 'nonce-n'; style-src 'self'; connect-src 'none'")))
  await page.goto('/guarded')
  expect(await page.evaluate(() => [(window as any).inline, (window as any).named, (window as any).why])).toEqual([undefined, 1, 'EvalError'])
  await expect(page.locator('#t')).toHaveCSS('color', 'rgb(0, 0, 0)')
  expect(await page.evaluate(() => fetch('/x').catch(e => e.message))).toBe('Failed to fetch')
  expect(said.filter(s => s.startsWith('error Executing inline script violates'))).toHaveLength(1)
  expect(said.some(s => s.startsWith('error Applying inline style violates'))).toBe(true)
  await expect(page.addScriptTag({ content: 'window.added = 1' })).rejects.toThrow()
})

test.describe('without policies', () => {
  test.use({ bypassCSP: true })
  test('bypassCSP switches a policy off', async ({ page }) => {
    await page.route('**/guarded', r => r.fulfill(page_with("default-src 'none'")))
    await page.goto('/guarded')
    await page.addScriptTag({ content: 'window.added = 1' })
    expect(await page.evaluate(() => [(window as any).inline, (window as any).added])).toEqual([1, 1])
    await expect(page.locator('#t')).toHaveCSS('color', 'rgb(255, 0, 0)')
  })
})

test('a request that fails is an error in the console', async ({ page }) => {
  await page.goto('/login.html')
  const said = page.waitForEvent('console')
  await page.evaluate(() => fetch('/not-there'))
  expect((await said).text()).toBe('Failed to load resource: the server responded with a status of 404 (Not Found)')
  expect((await said).type()).toBe('error')
  expect((await said).location().url).toContain('/not-there')
})
