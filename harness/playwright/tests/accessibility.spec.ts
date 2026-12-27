// What a page is to a screen reader, and so to getByRole: Playwright's own reading, and the browser's over the
// DevTools connection. Every expected value is Chromium's.
import { expect, test, type Page } from '@playwright/test'

const FORM = `<!doctype html><title>Order</title>
<h1 id=top>Order <b>now</b></h1>
<nav aria-labelledby=top><a href=/a>Home</a></nav>
<form aria-label=Address>
  <label>Mail <input id=mail type=email required aria-describedby=hint></label><p id=hint>Work mail</p>
  <fieldset><legend hidden>Old</legend><legend>Send by</legend><label><input type=radio name=by checked>Post</label></fieldset>
  <button disabled aria-expanded=true>Go<br>on</button>
  <div role=menuitem tabindex=0 aria-actions=edit>Save <button id=edit>Edit</button> file</div>
  <h2>seen <span style="visibility:hidden">not <i style="visibility:visible">again</i></span></h2>
</form>
<svg role=img width=9 height=9><title>Logo</title><rect width=5 height=5 /></svg>
<canvas><button>In a canvas</button></canvas><p aria-hidden=true>Nothing</p>`

const open = async (page: Page) => {
  await page.route('**/order.html', (r) => r.fulfill({ contentType: 'text/html', body: FORM }))
  await page.goto('/order.html')
  const cdp = await page.context().newCDPSession(page)
  await cdp.send('Accessibility.enable')
  return cdp
}

test('Playwright finds elements by role and name', async ({ page }) => {
  await open(page)
  await expect(page.getByRole('textbox', { name: 'Mail' })).toHaveAccessibleDescription('Work mail')
  await expect(page.getByRole('navigation', { name: 'Order now' })).toBeVisible()
  await expect(page.getByRole('radio', { name: 'Post', checked: true })).toHaveCount(1)
  await expect(page.getByRole('button', { name: 'Go on', disabled: true, expanded: true })).toHaveCount(1)
  await expect(page.locator('svg')).toHaveAccessibleName('Logo')
  await expect(page.locator('svg')).toHaveRole('img')
  await expect(page.locator('svg title')).toBeHidden()
  await expect(page.getByRole('form')).toMatchAriaSnapshot(`
    - form "Address":
      - text: Mail
      - textbox "Mail"
      - paragraph: Work mail`)
})

test('the accessibility tree over the DevTools connection', async ({ page }) => {
  const cdp = await open(page)
  const { nodes } = await cdp.send('Accessibility.getFullAXTree')
  const said = nodes.filter((n) => !n.ignored && n.name?.value && !['StaticText', 'InlineTextBox'].includes(n.role!.value)).map((n) => `${n.role!.value} ${n.name!.value}`)
  expect(said).toEqual([
    'RootWebArea Order', 'heading Order now', 'navigation Order now', 'link Home', 'form Address', 'textbox Mail', 'group Send by', 'radio Post',
    'button Go on', 'menuitem Save file', 'button Edit', 'heading seen again', 'image Logo',
  ])
  const known = new Set(nodes.map((n) => n.nodeId))
  expect(nodes.filter((n) => n.parentId && !known.has(n.parentId))).toEqual([])

  const { result } = await cdp.send('Runtime.evaluate', { expression: 'document.querySelector("#mail")' })
  const [mail] = (await cdp.send('Accessibility.getPartialAXTree', { objectId: result.objectId, fetchRelatives: false })).nodes
  expect([mail.role!.value, mail.name!.value, mail.description!.value]).toEqual(['textbox', 'Mail', 'Work mail'])
  const properties = Object.fromEntries(mail.properties!.map((p) => [p.name, p.value]))
  expect(properties).toMatchObject({ required: { value: true }, focusable: { value: true }, labelledby: { type: 'nodeList', relatedNodes: [{ text: 'Mail ' }] } })
  expect(properties.describedby).toMatchObject({ value: 'hint', relatedNodes: [{ idref: 'hint' }] })

  const all = await cdp.send('Runtime.evaluate', { expression: 'document' })
  const found = await cdp.send('Accessibility.queryAXTree', { objectId: all.result.objectId, role: 'button', accessibleName: 'Go on' })
  expect(found.nodes.map((n) => n.name!.value)).toEqual(['Go on'])
})
