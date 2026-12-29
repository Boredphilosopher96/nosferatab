// Plays the game as a visitor does: real clicks on every "play the game", real keys, never the script's own handles.
//   node site/check-game.mjs http://localhost:8098/nosferatab/ [chromium|firefox|webkit]
// Needs Playwright, and out/site served at that address.
import { createRequire } from 'node:module'
const pw = createRequire(import.meta.url)('playwright')
const [url = 'http://localhost:8098/nosferatab/', engine = 'chromium'] = process.argv.slice(2)
const browser = await pw[engine].launch()
let bad = 0
const check = (name, ok, more = '') => { if (!ok) bad++; console.log(ok ? 'ok  ' : 'FAIL', name, more) }
const middle = async (l) => { const r = await l.boundingBox(); return [r.x + r.width / 2, r.y + r.height / 2] }

async function visit({ size = [1440, 900], dpr = 1, slow = 1, castle = true, wait = 2500, touch = false } = {}) {
  const c = await browser.newContext({ viewport: { width: size[0], height: size[1] }, deviceScaleFactor: dpr, ...(touch && engine !== 'firefox' ? { hasTouch: true, isMobile: true } : {}) })
  const p = await c.newPage()
  p.on('pageerror', (e) => check('no script error', false, e.message))
  // The 3D castle also on machines without a graphics chip.
  if (castle) await p.addInitScript(() => { const g = HTMLCanvasElement.prototype.getContext; HTMLCanvasElement.prototype.getContext = function (t, a) { return g.call(this, t, t === 'webgl2' ? { ...a, failIfMajorPerformanceCaveat: false } : a) } })
  if (slow > 1 && engine === 'chromium') await (await c.newCDPSession(p)).send('Emulation.setCPUThrottlingRate', { rate: slow })
  await p.goto(url)
  await p.locator('.play').first().waitFor()
  await p.waitForTimeout(wait)
  return p
}
// A hand moves a little between press and release.
async function click(p, l, drift = 3, hold = 70) {
  await l.scrollIntoViewIfNeeded()
  const [x, y] = await middle(l)
  await p.mouse.move(x - 160, y - 90)
  await p.mouse.move(x, y, { steps: 6 })
  await p.mouse.down()
  await p.mouse.move(x + drift, y + 1, { steps: 2 })
  await p.waitForTimeout(hold)
  await p.mouse.up()
}
const opens = (p) => p.locator('dialog.arena[open]').waitFor({ timeout: 15000 }).then(() => true, () => false)
const walked = async (p, key) => {
  await p.keyboard.down(key)
  const ok = await p.waitForFunction(() => document.querySelector('.arena .hint').textContent !== 'arrow keys to walk', null, { timeout: 8000 }).then(() => true, () => false)
  await p.keyboard.up(key)
  return ok
}

const KEYS = ['ArrowUp', 'ArrowLeft', 'ArrowDown', 'ArrowRight']
const CASES = [{}, { castle: false }, { size: [1728, 1000], dpr: 2 }, { wait: 0 }, { slow: 4 }]
let k = 0
for (const how of CASES) for (const at of ['.buttons .play', '.hunt .play']) {
  const p = await visit(how), name = `${at} ${JSON.stringify(how)}`
  await click(p, p.locator(at), k % 2 ? 5 : 0, 40 + k * 13)
  const open = await opens(p)
  check(`${name} opens`, open)
  if (open) {
    await click(p, p.locator('.arena .card button').nth(k % 2))
    const key = KEYS[k++ % 4]
    check(`${name} walks with ${key}`, await walked(p, key))
  }
  await p.context().close()
}

{
  const p = await visit()
  await click(p, p.locator('.buttons .play'))
  await opens(p)
  await click(p, p.locator('.arena .card button').nth(1))
  await p.mouse.click(400, 400)
  check('walks after clicks into the picture', await walked(p, 'ArrowRight'))
  const hint = () => p.locator('.arena .hint').textContent()
  const top = await p.evaluate(() => scrollY)
  await p.keyboard.press('Space')
  await p.waitForTimeout(300)
  check('space throws the head', !/to throw/.test(await hint()), await hint())
  for (const key of KEYS) await p.keyboard.press(key, { delay: 80 })
  check('arrows leave the page where it is', await p.evaluate(() => scrollY) === top)
  await p.keyboard.press('p')
  check('p pauses', await p.locator('.arena .card.hold').isVisible())
  await click(p, p.locator('.arena .card button').first())
  await p.keyboard.press('Escape')
  check('escape pauses', await p.locator('.arena .card.hold').isVisible())
  await click(p, p.locator('.arena .card button').last())
  check('back to the page', await p.locator('.arena').count() === 0)
  await click(p, p.locator('.buttons .play'))
  check('opens a second time', await opens(p))
  await click(p, p.locator('.arena .card button').nth(1))
  check('walks the second time', await walked(p, 'ArrowLeft'))
  await p.context().close()
}
{
  const p = await visit()
  // Everything on the first screen that can be clicked gets its click.
  await p.evaluate(() => { window.got = []; addEventListener('click', (e) => { got.push(e.target.closest('a, button')); e.preventDefault(); e.stopImmediatePropagation() }, true) })
  const all = p.locator('a:visible, button:visible')
  for (let i = 0; i < await all.count(); i++) {
    const l = all.nth(i), [, y] = await middle(l)
    if (y < 0 || y > 900) continue
    await click(p, l, 1)
    check(`click arrives: ${(await l.innerText()).trim().slice(0, 40)}`, await l.evaluate((e) => got.at(-1) === e))
  }
  await p.context().close()
}
{
  const p = await visit()
  await p.route('**/game.wasm*', (r) => r.fulfill({ status: 404 }))
  const b = p.locator('.buttons .play')
  await click(p, b)
  await p.waitForTimeout(1500)
  const why = await p.locator('.why').innerText().catch(() => '')
  check('says why it did not load', /404/.test(why), why)
  await p.unroute('**/game.wasm*')
  await click(p, b)
  check('the next press opens it', await opens(p))
  await p.context().close()
}
if (engine !== 'firefox') for (const at of ['.buttons .play', '.hunt .play']) {
  const p = await visit({ size: [390, 844], dpr: 3, touch: true })
  await p.locator(at).tap()
  check(`${at} opens with a finger`, await opens(p))
  await p.context().close()
}
await browser.close()
console.log(bad ? `${bad} failed` : 'all passed')
process.exit(bad ? 1 : 0)
