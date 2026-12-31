import { test, expect, type Page } from '@playwright/test'

// Steps that Playwright repeats until they come true are kept in the browser, which knows them by the text of
// Playwright's own functions (agent/driver/looks.blood). If a version of Playwright writes them in another way, all still
// works, but a page at rest then takes the full time of its timers.
const HTML = `<!doctype html><title>before</title><button id=b disabled>Save</button><p id=t>before</p><p id=gone>x</p>
  <ul><li>a</ul><select><option>one</select><input readonly><input id=c type=checkbox>`
const kinds: [string, string, (page: Page) => Promise<unknown>][] = [
  ['toHaveText', 't.textContent = "after"', (p) => expect(p.locator('#t')).toHaveText('after')],
  ['not.toHaveText', 't.textContent = "after"', (p) => expect(p.locator('#t')).not.toHaveText('before')],
  ['toBeVisible', 'document.body.append(Object.assign(document.createElement("i"), { textContent: "new" }))', (p) => expect(p.getByText('new')).toBeVisible()],
  ['toBeHidden', 'gone.remove()', (p) => expect(p.locator('#gone')).toBeHidden()],
  ['toBeEnabled', 'b.disabled = false', (p) => expect(p.locator('#b')).toBeEnabled()],
  ['toBeChecked', 'c.checked = true', (p) => expect(p.locator('#c')).toBeChecked()],
  ['toHaveCount', 'document.querySelector("ul").innerHTML += "<li>b"', (p) => expect(p.locator('li')).toHaveCount(2)],
  ['toHaveText of a list', 'document.querySelector("ul").innerHTML += "<li>b"', (p) => expect(p.locator('li')).toHaveText(['a', 'b'])],
  ['toHaveText of an empty list', 'document.querySelector("li").remove()', (p) => expect(p.locator('li')).toHaveText([])],
  ['toHaveTitle', 'document.title = "after"', (p) => expect(p).toHaveTitle('after')],
  ['toHaveURL', 'location.hash = "after"', (p) => expect(p).toHaveURL(/after/)],
  ['textContent', 't.outerHTML += "<p id=late>late</p>"', (p) => p.locator('#late').textContent()],
  ['waitFor', 'gone.style.display = "none"', (p) => p.locator('#gone').waitFor({ state: 'hidden' })],
  ['click', 'b.disabled = false', (p) => p.locator('#b').click()],
  ['fill', 'document.querySelector("input").readOnly = false', (p) => p.locator('input').first().fill('x')],
  ['selectOption', 'document.querySelector("select").innerHTML += "<option>two"', (p) => p.locator('select').selectOption('two')],
]
for (const [name, change, step] of kinds) {
  test(`${name} waits in the browser`, async ({ page }) => {
    test.skip(/chrom/i.test(process.env.BROWSER ?? ''), 'Chromium does not do that')
    await page.setContent(HTML)
    await page.evaluate((change) => { setTimeout(() => (0, eval)(change), 900) }, change)
    const start = performance.now()
    await step(page)
    expect(performance.now() - start).toBeLessThan(600)
  })
}
