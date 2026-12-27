import { test, expect } from '@playwright/test'

// Assertions and actions that have to wait. Our browser keeps such a question until it comes true, and lets the
// page's timers run ahead meanwhile, so these say what must stay as if Playwright had asked again and again.

const show = `<p id=state>waiting</p><script>
  const say = (text, after) => setTimeout(() => { state.textContent = text }, after)
</script>`

test('sees what comes later', async ({ page }) => {
  await page.setContent(`${show}<script>say('almost', 200); say('there', 600)
    setTimeout(() => { const b = document.createElement('button'); b.textContent = 'Go'; b.onclick = () => say('gone', 300); document.body.append(b) }, 700)</script>`)
  await expect(page.locator('#state')).toHaveText('there')
  await page.getByRole('button', { name: 'Go' }).click()
  await expect(page.locator('#state')).toHaveText('gone')
  await expect(page.locator('#state')).not.toHaveText('there')
})

test('sees a state that does not last', async ({ page }) => {
  await page.setContent(`${show}<script>say('saved', 300); say('', 700)</script>`)
  await expect(page.locator('#state')).toHaveText('saved')
  await expect(page.locator('#state')).toHaveText('')
})

test('waits for something to go', async ({ page }) => {
  await page.setContent(`${show}<script>setTimeout(() => state.remove(), 400)</script>`)
  await expect(page.locator('#state')).toBeVisible()
  await expect(page.locator('#state')).toBeHidden()
  await expect(page.locator('#state')).not.toBeVisible()
  await expect(page.locator('#state')).toHaveCount(0)
  await page.locator('#state').waitFor({ state: 'detached' })
})

test('counts and waits for elements', async ({ page }) => {
  await page.setContent(`<ul></ul><script>let n = 0; const t = setInterval(() => { document.querySelector('ul').append(document.createElement('li')); if (++n === 5) clearInterval(t) }, 100)</script>`)
  await page.locator('li').nth(2).waitFor({ state: 'attached' })
  await expect(page.locator('li')).toHaveCount(5)
  await expect(page.locator('li')).not.toHaveCount(4)
})

test('a page does not run ahead while its driver acts', async ({ page }) => {
  await page.setContent(`<input oninput="clearTimeout(window.t); window.t = setTimeout(() => { out.textContent += value + ' ' }, 300)"><p id=out></p>`)
  await page.locator('input').pressSequentially('abc')
  await expect(page.locator('#out')).toHaveText('abc')
})

test('a server is not overtaken', async ({ page }) => {
  await page.route('**/late', async (route) => { await new Promise((f) => setTimeout(f, 250)); await route.fulfill({ body: 'answer' }) })
  await page.goto('/login.html')
  await page.evaluate(() => {
    const p = document.createElement('p')
    p.id = 'state'
    document.body.append(p)
    const say = (text: string) => { p.textContent ||= text }
    setTimeout(() => say('too late'), 900)
    fetch('/late').then((r) => r.text()).then(say)
  })
  await expect(page.locator('#state')).toHaveText('answer')
})

test('a function of the test is not overtaken', async ({ page }) => {
  await page.exposeFunction('ask', async () => { await new Promise((f) => setTimeout(f, 100)); return 'answer' })
  await page.setContent(`${show}<script>const first = (t) => { if (state.textContent === 'waiting') state.textContent = t }; ask().then(first); setTimeout(first, 800, 'too late')</script>`)
  await expect(page.locator('#state')).toHaveText('answer')
})

test('what waits is answered when the page goes elsewhere or asks something', async ({ page }) => {
  await page.setContent(`${show}<script>setTimeout(() => { location.href = '${test.info().project.use.baseURL}/login.html' }, 200)</script>`)
  await expect(page.getByLabel('Password')).toBeVisible()
  page.on('dialog', async (d) => { await new Promise((f) => setTimeout(f, 50)); await d.accept('yes') })
  await page.evaluate(() => { setTimeout(() => { document.body.append(prompt('Really?') ?? 'no') }, 100) })
  await expect(page.locator('body')).toContainText('yes')
})

test('other commands go on meanwhile', async ({ page }) => {
  await page.setContent(show)
  const seen = expect(page.locator('#state')).toHaveText('told', { timeout: 3000 })
  await page.waitForTimeout(150)
  expect(await page.evaluate(() => state.textContent)).toBe('waiting')
  await page.evaluate(() => { state.textContent = 'told' })
  await seen
})

declare const state: HTMLElement

test('a failure tells the last state', async ({ page }) => {
  await page.setContent(`${show}<script>say('almost', 100)</script>`)
  const error = await expect(page.locator('#state')).toHaveText('there', { timeout: 900 }).then(() => null, (e: Error) => e)
  expect(error?.message).toContain('"almost"')
  expect(error?.message).toContain('there')
  const short = Date.now()
  await expect(expect(page.locator('#none')).toBeVisible({ timeout: 100 })).rejects.toThrow(/element\(s\) not found/)
  expect(Date.now() - short).toBeLessThan(1500)
  await page.setContent('<p>a</p><p>b</p>')
  await expect(expect(page.locator('p')).toHaveText('a', { timeout: 2000 })).rejects.toThrow(/strict mode violation/)
})

test('sees what only a control, the focus, a frame or a style tells', async ({ page }) => {
  await page.setContent(`<style>#late { visibility: hidden } .on #late { visibility: visible }</style>
    <input id=text><input id=box type=checkbox><button id=late>late</button><button id=used disabled>used</button><iframe srcdoc="<p id=inner>before</p>"></iframe><script>
    const $ = (id) => document.getElementById(id), after = (ms, f) => setTimeout(f, ms)
    after(300, () => { $('text').value = 'typed' }); after(500, () => { $('box').checked = true }); after(700, () => $('text').focus())
    after(900, () => { document.body.className = 'on' }); after(1100, () => { $('used').disabled = false })
    after(1300, () => { document.querySelector('iframe').contentDocument.getElementById('inner').textContent = 'after' })</script>`)
  await expect(page.locator('#text')).toHaveValue('typed')
  await expect(page.locator('#box')).toBeChecked()
  await expect(page.locator('#text')).toBeFocused()
  await expect(page.locator('#late')).toBeVisible()
  await expect(page.locator('#used')).toBeEnabled()
  await expect(page.frameLocator('iframe').locator('#inner')).toHaveText('after')
})

test('a page at rest is told of at once', async ({ page }) => {
  await page.setContent('<p id=state>waiting</p>')
  await expect(page.locator('#state')).toBeVisible()
  const from = Date.now()
  for (let i = 0; i < 5; i++) await expect(page.locator('#state')).toHaveText('there', { timeout: 1 }).catch(() => {})
  expect(Date.now() - from).toBeLessThan(1000)
})
