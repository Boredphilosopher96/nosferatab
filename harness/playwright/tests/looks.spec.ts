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

test('an action waits until its element can be used', async ({ page }) => {
  await page.setContent(`<style>#over { position: fixed; inset: 0 } #late { display: none } .on #late { display: inline }</style>
    <button id=save disabled>Save</button><button id=late>Late</button><input id=text readonly><select id=pick><option>one</select><button id=under>Under</button><p id=out></p><script>
    const $ = (id) => document.getElementById(id), after = (ms, f) => setTimeout(f, ms)
    for (const id of ['save', 'late', 'under']) $(id).onclick = () => { $('out').textContent += id + ' ' }
    $('text').oninput = $('pick').onchange = (e) => { $('out').textContent += e.target.value + ' ' }
    after(450, () => { $('save').disabled = false }); after(900, () => { document.body.className = 'on' })
    after(1300, () => { $('text').readOnly = false }); after(1700, () => { $('pick').innerHTML += '<option>two' })
    const cover = () => { const d = document.createElement('div'); d.id = 'over'; document.body.append(d); setTimeout(() => d.remove(), 700) }</script>`)
  await page.locator('#save').click()
  await page.locator('#late').click()
  await page.locator('#text').fill('typed')
  expect(await page.locator('#pick').selectOption('two')).toEqual(['two'])
  await page.evaluate('cover()')
  await page.locator('#under').click()
  await expect(page.locator('#out')).toHaveText('save late typed two under')
  await page.evaluate(() => { document.querySelector<HTMLButtonElement>('#save')!.disabled = true })
  await expect(page.locator('#save').click({ timeout: 700 })).rejects.toThrow(/element is not enabled/)
  await expect(page.locator('#pick').selectOption('three', { timeout: 700 })).rejects.toThrow(/did not find some options/)
})

test('waits for a list', async ({ page }) => {
  await page.setContent(`<ul></ul><script>const fill = (n, ms) => setTimeout(() => { document.querySelector('ul').innerHTML = Array.from({ length: n }, (_, i) => '<li class=c>row ' + i).join('') }, ms)
    fill(1, 200); fill(3, 400); fill(0, 900)</script>`)
  const rows = page.locator('li')
  await expect(rows).toHaveText(['row 0', 'row 1', 'row 2'])
  await expect(rows).toContainText(['0', '2'])
  await expect(rows).toHaveClass(['c', 'c', 'c'])
  await expect(rows).not.toHaveText(['row 0', 'row 1', 'row 2'])
  await expect(rows).toHaveText([])
  const error = await expect(rows).toHaveText(['none'], { timeout: 600 }).then(() => null, (e: Error) => e)
  expect(error?.message).toContain('none')
})

test('waits for an element to hide, to show and to go', async ({ page }) => {
  await page.setContent(`${show}<script>const at = (ms, f) => setTimeout(f, ms)
    at(400, () => { state.style.display = 'none' }); at(900, () => { state.style.display = '' }); at(1500, () => state.remove())</script>`)
  const it = page.locator('#state')
  await it.waitFor()
  await it.waitFor({ state: 'hidden' })
  await it.waitFor({ state: 'visible' })
  await it.waitFor({ state: 'detached' })
  expect(await it.count()).toBe(0)
})

test('a failure shows the element as it is at the end', async ({ page }) => {
  await page.setContent(`<button id=state>waiting</button><script>setTimeout(() => { state.innerHTML = 'almost <b>there</b>' }, 300)</script>`)
  const error = await expect(page.locator('#state')).toHaveText('done', { timeout: 1500 }).then(() => null, (e: Error) => e)
  expect(error?.message).toContain('almost there')
  await expect(expect(page).toHaveURL(/nowhere/, { timeout: 500 })).rejects.toThrow(/nowhere/)
})

test('an action that was given up does not come later', async ({ page }) => {
  await page.setContent(`<input id=text type=date readonly><button id=save disabled onclick="text.value = '2026-01-01'">Save</button>`)
  for (const act of [() => page.locator('#text').fill('2026-12-31', { timeout: 150 }), () => page.locator('#save').click({ timeout: 150 })]) {
    await page.evaluate(() => { setInterval(() => { document.body.dataset.at = `${Date.now()}` }, 20) })
    await expect(act()).rejects.toThrow(/Timeout 150ms exceeded/)
    await page.evaluate(() => { for (const e of document.querySelectorAll('input, button')) { e.removeAttribute('readonly'); e.removeAttribute('disabled') } })
    await page.waitForTimeout(500)
    expect(await page.locator('#text').inputValue()).toBe('')
    await page.evaluate(() => { document.querySelector('button')!.disabled = true })
  }
})
