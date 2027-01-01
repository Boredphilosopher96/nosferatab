import { test, expect } from '@playwright/test'
import { readFileSync } from 'node:fs'
import { createRequire } from 'node:module'
import { dirname, join } from 'node:path'

// Nosferatab lets Playwright's script for traces pass over what hasn't changed (agent/driver/tracing.blood). It knows the
// script by its text, so a new version of Playwright can need another entry there.
const lib = dirname(createRequire(createRequire(import.meta.url).resolve('@playwright/test')).resolve('playwright-core/package.json'))
const script = () => {
  const all = readFileSync(join(lib, 'lib/coreBundle.js'), 'utf8')
  const from = all.indexOf('function frameSnapshotStreamer')
  return all.slice(from, all.indexOf('\n}\n', from) + 2)
}

test('the script of a trace is known', async ({ browser, baseURL }) => {
  test.skip(!process.env.BROWSER || process.env.BROWSER.includes('chrome'), 'only Nosferatab changes it')
  const context = await browser.newContext({ baseURL })
  const page = await context.newPage()
  await page.goto('/login.html')
  // A second try is traced by the runner.
  if (!test.info().retry) await context.tracing.start({ snapshots: true })
  const eased = () => page.evaluate(() => Object.keys(window).filter((k) => k.startsWith('__playwright_snapshot_streamer')).map((k) => 'contains_' in (window as any)[k]))
  // In the document that was there, and in one that comes later.
  expect(await eased()).toEqual([true])
  await page.goto('/login.html')
  expect(await eased()).toEqual([true])
  await context.close()
})

test('snapshots of a trace are those of the whole walk', async ({ page, context }) => {
  test.setTimeout(120_000)
  const cdp = await context.newCDPSession(page)
  const run = async (expression: string) => {
    const r = await cdp.send('Runtime.evaluate', { expression, returnByValue: true })
    expect(r.exceptionDetails).toBeUndefined()
    return r.result.value
  }
  for (const seed of [1, 2, 3, 4]) {
    await page.goto('/login.html')
    await page.setContent('<!doctype html><title>t</title><style>.a{color:red}.s{height:50px;overflow:auto;width:80px}</style><body><div id=r></div>')
    // The second has another name, so it stays as it is.
    await run(`(${script()})("__fast", false)`)
    await run(`(${script().replace('Streamer', 'Streamer_')})("__whole", false)`)
    await run(`(${changes})(${seed * 7919 + 13})`)
    expect(await run(`['__fast', '__whole'].map((k) => 'contains_' in window[k])`)).toEqual([!/chrome/.test(process.env.BROWSER ?? 'chrome'), false])
    for (let i = 0; i < 80; i++) {
      const reset = i % 17 === 9 ? '"history"' : i % 5 === 3 ? '"targets"' : ''
      const [did, fast, whole] = await run(`(() => { const did = mutate(); return [did, ...['__fast', '__whole'].map((k) => JSON.stringify(window[k].captureSnapshot(${reset}).html))] })()`)
      expect(fast, `seed ${seed}, step ${i}: ${did}`).toBe(whole)
    }
  }
})

// Runs in the page: `mutate` does some of what pages do to a document, always the same for a seed.
function changes(seed: number) {
  const random = (below: number) => (seed = (seed * 1103515245 + 12345) & 0x7fffffff, (seed >> 8) % below)
  const root = document.getElementById('r')!
  const removed: Element[] = []
  const names = ['div', 'p', 'span', 'ul', 'li', 'input', 'textarea', 'select', 'button', 'dialog', 'details', 'a', 'img', 'canvas', 'iframe', 'x-new', 'table', 'svg', 'style', 'template', 'script', 'noscript']
  const make = (depth: number): Element => {
    const name = names[random(names.length)]
    if (name === 'svg') return document.createElementNS('http://www.w3.org/2000/svg', 'svg')
    const e = document.createElement(name) as any
    e.className = random(4) ? 'c' + random(4) : 's'
    if (name === 'select') for (let i = 0; i < 3; i++) e.append(new Option('o' + i))
    if (name === 'input') e.type = ['checkbox', 'radio', 'text'][random(3)]
    if (name === 'style') return e.textContent = '.q{color:blue}', e
    if (name === 'script') return e.type = 'x/y', e
    if (random(8) === 0) e.setAttribute('popover', '')
    if (random(9) === 0 && ['div', 'p', 'span'].includes(name)) {
      e.inside = e.attachShadow({ mode: random(3) ? 'open' : 'closed' })
      e.inside.innerHTML = '<b>in</b><slot></slot>'
    }
    if (depth < 3) for (let i = random(4); i > 0; i--) e.append(random(3) ? make(depth + 1) : 't' + random(9))
    return e
  }
  for (let i = 0; i < 25; i++) root.append(make(0))
  const any = (what = '*'): any => {
    const all = root.querySelectorAll(what)
    return all.length ? all[random(all.length)] : make(3)
  }
  const text = (): Text => {
    const walk = document.createTreeWalker(root, NodeFilter.SHOW_TEXT)
    const all: Text[] = []
    while (walk.nextNode()) all.push(walk.currentNode as Text)
    return all[random(all.length)] ?? new Text('x')
  }
  const kinds: Record<string, () => void> = {
    attribute: () => any().setAttribute('data-k', random(5)),
    'same attribute': () => { const e = any(); e.setAttribute('class', e.getAttribute('class') ?? '') },
    'no attribute': () => any().removeAttribute('class'),
    style: () => { any().style.width = random(200) + 'px' },
    'attribute node': () => { const a = any().attributes[0]; if (a) a.value = 'n' + random(9) },
    text: () => { text().data = 'x' + random(99) },
    append: () => text().appendData('+'),
    split: () => { text().splitText(0) },
    normalize: () => any().normalize(),
    insert: () => any().append(make(2)),
    before: () => any().before(make(2)),
    comment: () => any().append(document.createComment('q')),
    remove: () => { const e = any(); e.remove(); removed.push(e) },
    back: () => { const e = removed.pop(); if (e) root.insertBefore(e, root.childNodes[random(root.childNodes.length + 1)] ?? null) },
    'change what is out': () => { removed.at(-1)?.setAttribute('w', String(random(9))) },
    'out and in': () => { const e = any(); const [up, next] = [e.parentNode, e.nextSibling]; if (up) { e.remove(); up.insertBefore(e, next) } },
    move: () => { const [e, to] = [any(), any()]; if (!e.contains(to)) to.append(e) },
    parse: () => { any().innerHTML = `<i>h${random(9)}</i><b title=q>z</b>` },
    copy: () => root.append(any().cloneNode(true)),
    adopt: () => { const e = any(); document.implementation.createHTMLDocument('').body.append(e); root.append(e) },
    value: () => { any('input, textarea').value = 'v' + random(99) },
    check: () => { const e = any('input'); e.checked = !e.checked },
    select: () => { any('select').selectedIndex = random(3) },
    scroll: () => { const e = any('.s'); e.scrollTop = random(60); e.scrollLeft = random(20) },
    'scroll away': () => { for (const e of document.querySelectorAll<HTMLElement>('.s')) e.style.overflow = random(2) ? 'visible' : '' },
    'scroll the page': () => scrollTo(0, random(500)),
    popover: () => any('[popover]').togglePopover(),
    dialog: () => { const e = any('dialog'); if (e.open) e.close(); else if (random(2)) e.showModal(); else e.show() },
    details: () => { const e = any('details'); e.open = !e.open },
    shadow: () => { for (const e of root.querySelectorAll<any>('div, p, span')) if (e.inside && random(2)) e.inside.append('s' + random(9)) },
    'late shadow': () => { any('div').attachShadow({ mode: 'open' }).innerHTML = '<u>late</u>' },
    define: () => customElements.define('x-new', class extends HTMLElement { connectedCallback() { this.title = 'up' } }),
    target: () => any().dispatchEvent(new CustomEvent('__playwright_mark_target__', { bubbles: true, composed: true })),
    rule: () => { document.styleSheets[0].insertRule(`.n${random(9)} { top: 0 }`) },
    body: () => document.body.setAttribute('lang', 'l' + random(9)),
    nothing: () => {},
  }
  ;(window as any).mutate = () => {
    const did: string[] = []
    for (let i = random(4); i >= 0; i--) {
      const name = Object.keys(kinds)[random(Object.keys(kinds).length)]
      did.push(name)
      // Some can't be done to what was found, such as a second shadow tree.
      try { kinds[name]() } catch { did.push('failed') }
    }
    return did.join(', ')
  }
}
