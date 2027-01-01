// What scripts use around a page: its errors, coverage, metrics and a browser that remembers.
import { chromium, expect, test } from '@playwright/test'
import { execFileSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

test('errors of the page come with name, message and stack', async ({ page }) => {
  const errors: Error[] = []
  page.on('pageerror', (e) => errors.push(e))
  await page.goto('/account.html')
  await page.evaluate(() => {
    const add = (text: string) => document.head.appendChild(Object.assign(document.createElement('script'), { textContent: text }))
    add('function sell() { throw new TypeError("no price") }\nsetTimeout(sell)')
    add('setTimeout(() => { throw "just text" }, 5)')
    add('setTimeout(() => Promise.reject(new RangeError("too late")), 10)')
    add('setTimeout(() => Promise.reject("nothing more"), 15)')
  })
  await expect.poll(() => errors.length).toBe(4)
  expect(errors.map((e) => [e.name, e.message])).toEqual([
    ['TypeError', 'no price'], ['', 'just text'], ['RangeError', 'too late'], ['', 'nothing more'],
  ])
  expect(errors[0].stack).toContain('at sell')
  const refused = await page.evaluate(() => document.querySelector('[')).catch((e: Error) => e.message)
  expect(refused).toContain("SyntaxError: Failed to execute 'querySelector' on 'Document': '[' is not a valid selector.")
})

test('coverage says which rules and functions were used', async ({ page }) => {
  await Promise.all([page.coverage.startCSSCoverage(), page.coverage.startJSCoverage()])
  await page.route('**/covered.html', (r) => r.fulfill({
    contentType: 'text/html',
    body: '<style>/* é😀 */.a { color: red }\n.b { color: blue }\n@media screen { p.a { margin: 0 } }</style><p class=a>x</p><script>function used() {} function idle() {} used()</script>',
  }))
  await page.goto('/covered.html')
  const [css, js] = [await page.coverage.stopCSSCoverage(), await page.coverage.stopJSCoverage()]
  expect(css.map((c) => c.ranges.map((r) => c.text!.slice(r.start, r.end)))).toEqual([['.a { color: red }', 'screen ', 'p.a { margin: 0 }']])
  const counts = Object.fromEntries(js[0].functions.map((f) => [f.functionName, f.ranges[0].count]))
  expect(counts).toMatchObject({ used: 1, idle: 0 })
  const cdp = await page.context().newCDPSession(page)
  await cdp.send('Performance.enable')
  const { metrics } = await cdp.send('Performance.getMetrics')
  for (const name of ['Nodes', 'JSHeapUsedSize', 'NavigationStart']) {
    expect(metrics.find((m) => m.name === name)!.value).toBeGreaterThan(0)
  }
})

test('a persistent context remembers', async ({ baseURL }) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'remembers-'))
  const seen: unknown[] = []
  for (let i = 0; i < 2; i++) {
    const context = await chromium.launchPersistentContext(folder, { executablePath: process.env.BROWSER, baseURL })
    const [page] = context.pages()
    await page.goto('/account.html')
    seen.push(await page.evaluate(() => {
      const was = [localStorage.getItem('visits'), document.cookie]
      localStorage.setItem('visits', '1')
      document.cookie = 'seen=yes; max-age=600'
      return was
    }), (await context.cookies()).length)
    await context.close()
  }
  expect(seen).toEqual([[null, ''], 1, ['1', 'seen=yes'], 1])
  fs.rmSync(folder, { recursive: true })
})

test('nothing written right before the end is lost', async ({ baseURL }, info) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'last-words-'))
  const videos = info.outputPath('videos')
  const open = () => chromium.launchPersistentContext(folder, { executablePath: process.env.BROWSER, baseURL, recordVideo: { dir: videos } })
  const first = await open()
  await first.tracing.start({ screenshots: true, snapshots: true })
  const page = first.pages()[0]
  await page.goto('/account.html')
  await page.evaluate(() => { document.body.insertAdjacentHTML('beforeend', '<a id=save download="orders.csv" href="data:text/csv,a%2Cb">Export</a>') })
  const [download] = await Promise.all([page.waitForEvent('download'), page.click('#save')])
  await download.saveAs(info.outputPath('orders.csv'))
  await first.tracing.stop({ path: info.outputPath('trace.zip') })
  await page.evaluate(() => new Promise<void>((done, fail) => {
    const ask = indexedDB.open('orders', 1)
    ask.onupgradeneeded = () => ask.result.createObjectStore('rows')
    ask.onerror = fail
    ask.onsuccess = () => {
      const t = ask.result.transaction('rows', 'readwrite')
      for (let i = 0; i < 200; i++) t.objectStore('rows').put('x'.repeat(5000), i)
      t.oncomplete = () => {
        localStorage.setItem('last', 'y'.repeat(100_000))
        document.cookie = 'last=word; max-age=600'
        done()
      }
    }
  }))
  await first.close()
  expect(fs.readFileSync(info.outputPath('orders.csv'), 'utf8')).toBe('a,b')
  expect(fs.statSync(info.outputPath('trace.zip')).size).toBeGreaterThan(1000)
  expect(fs.statSync(await page.video()!.path()).size).toBeGreaterThan(1000)
  // Neither the browser nor the process that holds its profile stays behind.
  expect(execFileSync('ps', ['-axww', '-o', 'args='], { encoding: 'utf8' }).split('\n').filter((l) => l.includes(folder))).toEqual([])

  const second = await open()
  const again = second.pages()[0]
  await again.goto('/account.html')
  expect(await again.evaluate(() => new Promise((done) => {
    const ask = indexedDB.open('orders', 1)
    ask.onsuccess = () => {
      const all = ask.result.transaction('rows').objectStore('rows').getAll()
      all.onsuccess = () => done([all.result.length, all.result[199]?.length, localStorage.getItem('last')?.length, document.cookie])
    }
  }))).toEqual([200, 5000, 100_000, 'last=word'])
  await second.close()
  fs.rmSync(folder, { recursive: true })
})

test('answers to requests of a worker', async ({ page }) => {
  await page.goto('/account.html')
  const kinds: string[] = []
  await page.route('**/made-up/**', (route) => { kinds.push(route.request().resourceType()); return route.fulfill({ json: { from: 'the test' } }) })
  const said = await page.evaluate(() => new Promise((done) => {
    const code = `fetch('${location.origin}/made-up/a').then((r) => r.json()).then((v) => {
      const x = new XMLHttpRequest(); x.open('GET', '${location.origin}/made-up/b'); x.onload = () => postMessage([v.from, x.responseText]); x.send() })`
    new Worker(URL.createObjectURL(new Blob([code]))).onmessage = (e) => done(e.data)
  }))
  expect(said).toEqual(['the test', '{"from":"the test"}'])
  expect(kinds).toEqual(['fetch', 'xhr'])
})

test('the address right after a script changed it, and elements without a box', async ({ page }) => {
  await page.goto('/account.html')
  await page.evaluate(() => { history.pushState(0, '', '/moved'); document.body.insertAdjacentHTML('beforeend', '<div role="cell" style="display:contents"><div>Open it</div></div>') })
  expect(new URL(page.url()).pathname).toBe('/moved')
  await page.evaluate(() => { document.querySelector('[role=cell]')!.addEventListener('click', () => { location.hash = 'open' }) })
  await page.getByRole('cell').click()
  expect(new URL(page.url()).hash).toBe('#open')
})

test('text from an input method, and compressed streams', async ({ page }) => {
  await page.evaluate(() => { document.body.insertAdjacentHTML('beforeend', '<input id=typed value=ab>'); const i = document.querySelector<HTMLInputElement>('#typed')!; i.focus(); i.setSelectionRange(1, 1) })
  const cdp = await page.context().newCDPSession(page)
  await cdp.send('Input.imeSetComposition', { text: 'す', selectionStart: 1, selectionEnd: 1 })
  await expect(page.locator('#typed')).toHaveValue('aすb')
  await cdp.send('Input.insertText', { text: '寿司' })
  await expect(page.locator('#typed')).toHaveValue('a寿司b')
  const said = await page.evaluate(async () => {
    const pack = new Response(new Blob(['abcabcabc']).stream().pipeThrough(new CompressionStream('deflate')))
    const bytes = new Uint8Array(await pack.arrayBuffer())
    return [[...bytes].join(), await new Response(new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate'))).text()]
  })
  expect(said).toEqual(['120,156,75,76,74,78,4,35,0,17,61,3,115', 'abcabcabc'])
})

test('a picture from the clipboard comes with a paste', async ({ page, context }) => {
  await context.grantPermissions(['clipboard-read', 'clipboard-write'])
  await page.goto('/account.html')
  const pasted = page.evaluate(async () => {
    const canvas = document.createElement('canvas')
    const png = await new Promise<Blob>((done) => canvas.toBlob((b) => done(b!)))
    await navigator.clipboard.write([new ClipboardItem({ 'image/png': png, 'text/plain': new Blob(['Caption'], { type: 'text/plain' }) })])
    document.body.dataset.ready = ''
    return new Promise((done) => document.addEventListener('paste', (e) => {
      const d = e.clipboardData!
      done([[...d.types], d.files[0]?.name, d.files[0]?.type])
    }))
  })
  await page.locator('body[data-ready]').waitFor()
  await page.keyboard.press('ControlOrMeta+v')
  expect(await pasted).toEqual([['text/plain', 'Files'], 'image.png', 'image/png'])
})

// Monaco reads it that way, and pasted nothing without.
test('a page may read the clipboard while a key pastes, and not later', async ({ page }) => {
  await page.goto('/account.html')
  await page.evaluate(() => {
    document.body.innerHTML = '<div contenteditable>words</div>'
    const read = async (when: string) => `${when}: ${await navigator.clipboard.readText().catch((e) => e.name)}`
    const later = () => new Promise((done) => setTimeout(done, 0)).then(() => read('later'))
    const said: Promise<string>[] = []
    addEventListener('paste', async (e) => {
      if (!e.isTrusted) return said.push(read('made up'))
      said.push(read('pasting'), later())
      document.body.dataset.said = (await Promise.all(said)).join()
    })
    dispatchEvent(new ClipboardEvent('paste'))
  })
  await page.locator('div').focus()
  for (const key of 'acv') await page.keyboard.press(`ControlOrMeta+${key}`)
  await expect(page.locator('body')).toHaveAttribute('data-said', 'made up: NotAllowedError,pasting: words,later: NotAllowedError')
})

test('what is copied is read after the page heard of it', async ({ page }) => {
  await page.goto('/account.html')
  const cases = {
    'changed text': ['<div id=e contenteditable>hello</div>', () => { const e = document.querySelector('#e')!; e.textContent = 'changed'; getSelection()!.selectAllChildren(e) }, 'changed'],
    'smaller selection': ['<input id=e value=hello>', () => document.querySelector<HTMLInputElement>('#e')!.setSelectionRange(1, 3), 'el'],
    'password now': ['<input id=e value=secret>', () => { document.querySelector<HTMLInputElement>('#e')!.type = 'password' }, 'el'],
  } as const
  for (const [name, [html, change, wanted]] of Object.entries(cases)) {
    await page.evaluate((html) => { document.body.innerHTML = `${html}<textarea></textarea>` }, html)
    await page.locator('#e').focus()
    await page.keyboard.press('ControlOrMeta+a')
    await page.evaluate((change) => addEventListener('copy', () => { new Function(`(${change})()`)() }, { once: true }), String(change))
    await page.keyboard.press('ControlOrMeta+c')
    await page.locator('textarea').focus()
    await page.keyboard.press('ControlOrMeta+v')
    await expect(page.locator('textarea'), name).toHaveValue(wanted)
  }
})

// TinyMCE deletes what was cut in a task of its own. A paste before that was deleted with it.
// In Chromium the paste still comes first in 2 of 24 runs; here it must not.
test('a key behind a slow one comes after what the page put off', async ({ page }) => {
  await page.goto('/account.html')
  await page.evaluate(() => {
    document.body.innerHTML = '<div contenteditable>words</div>'
    const said: string[] = []
    addEventListener('cut', () => {
      const from = performance.now()
      while (performance.now() - from < 40);
      setTimeout(() => said.push('put off'), 0)
    })
    addEventListener('paste', () => {
      setTimeout(() => said.push('timer'), 0)
      navigator.clipboard.readText().then(() => { said.push('clipboard'); document.body.dataset.said = said.join() })
      queueMicrotask(() => said.push('microtask'))
      said.push('paste')
    })
  })
  await page.locator('div').focus()
  for (const key of 'axv') await page.keyboard.press(`ControlOrMeta+${key}`)
  await expect(page.locator('body')).toHaveAttribute('data-said', 'put off,paste,microtask,timer,clipboard')
})

// Grafana replaces a field about 160 ms after its dialog opens, while a test presses arrows and Enter in it. In Chromium the
// keys go to both fields then and the test fails; here what the page put off comes after them.
test('plain keys in a row stay together', async ({ page }) => {
  await page.goto('/account.html')
  await page.evaluate(() => {
    document.body.innerHTML = '<input>'
    let said: string[] = []
    addEventListener('keydown', e => {
      said.push(e.key)
      if (e.key === 'ArrowDown') {
        const from = performance.now()
        while (performance.now() - from < 20);
        const { port1, port2 } = new MessageChannel()
        port1.onmessage = () => said.push('put off')
        port2.postMessage(0)
      }
    })
    Object.assign(window, { told: () => { const was = said.join(); said = []; return was } })
  })
  await page.locator('input').focus()
  // Tasks wait 1.5 ms for the next key. A busy machine can take longer to bring it, so now and then one goes ahead.
  const tries: string[] = []
  for (let i = 0; i < 9; i++) {
    await Promise.all(['ArrowDown', 'ArrowUp', 'Enter'].map(key => page.keyboard.press(key)))
    await page.waitForTimeout(20)
    tries.push(await page.evaluate('told()'))
  }
  expect(tries.filter(t => t === 'ArrowDown,ArrowUp,Enter,put off').length, tries.join(' | ')).toBeGreaterThan(4)
})

// Grafana moves the focus 200 ms after a click, while its test fills a field in a dialog and presses keys in it. In Chromium
// the first key goes ahead of such a timer in 64 of 64 runs, if the page was busy when it came.
test('a key right after filling a field goes before the timers of a busy page', async ({ page }) => {
  await page.goto('/account.html')
  await page.evaluate(() => {
    document.body.innerHTML = '<input>'
    const said: string[] = []
    const work = (ms: number) => { const from = performance.now(); while (performance.now() - from < ms); }
    document.querySelector('input')!.addEventListener('input', () => {
      setTimeout(() => { said.push('timer'); document.body.dataset.said = said.join() }, 45)
      work(30)
      const { port1, port2 } = new MessageChannel()
      port1.onmessage = () => work(100)
      port2.postMessage(0)
    })
    addEventListener('keydown', e => { said.push(e.key) })
  })
  await page.locator('input').fill('x')
  await page.keyboard.press('ArrowDown')
  await expect(page.locator('body')).toHaveAttribute('data-said', 'ArrowDown,timer')
})

// Monaco deletes what was cut by a timer, and then the document stayed empty after Control+X, Control+V.
// In Chromium 12 of 12 shortcuts let a timer without a delay go first.
test('a paste right after a cut comes after a timer of the cut', async ({ page }) => {
  await page.goto('/account.html')
  await page.evaluate(() => {
    document.body.innerHTML = '<div contenteditable>words</div>'
    const said: string[] = []
    addEventListener('cut', () => { setTimeout(() => said.push('deleted'), 0) })
    addEventListener('paste', () => { said.push('paste'); document.body.dataset.said = said.join() })
  })
  await page.locator('div').focus()
  for (const key of 'axv') await page.keyboard.press(`ControlOrMeta+${key}`)
  await expect(page.locator('body')).toHaveAttribute('data-said', 'deleted,paste')
})

test('focus goes at once with the attribute that allowed it, and later with everything else', async ({ page }) => {
  await page.goto('/account.html')
  const said = await page.evaluate(async () => {
    const after = async (change: (b: HTMLButtonElement) => void) => {
      document.body.insertAdjacentHTML('beforeend', '<button tabindex=0>x</button>')
      const b = document.body.lastElementChild as HTMLButtonElement
      const log: string[] = []
      b.focus()
      b.addEventListener('blur', () => log.push('blur'))
      change(b)
      log.push(document.activeElement === b ? 'has it' : 'lost it')
      await new Promise((done) => requestAnimationFrame(() => setTimeout(done, 20)))
      const said = log.join()
      b.remove()
      return said
    }
    return [
      await after((b) => { b.disabled = true }), await after((b) => { b.removeAttribute('tabindex') }), await after((b) => { b.hidden = true }),
      await after((b) => { b.disabled = true; b.removeAttribute('tabindex') }), await after((b) => { b.disabled = true; b.setAttribute('tabindex', '-1') }),
    ]
  })
  expect(said).toEqual(['has it,blur', 'has it', 'blur,lost it', 'blur,lost it', 'blur,lost it'])
})

test('an init script finds a new window as it made it, with what the opener put there', async ({ page, context }) => {
  await context.addInitScript(() => {
    const w = window as any
    w.times = (w.times ?? 0) + 1
    addEventListener('load', () => { w.loads = (w.loads ?? 0) + 1 })
  })
  await page.goto('/tools.html')
  const [popup] = await Promise.all([context.waitForEvent('page'), page.evaluate(() => { (window.open('/tools.html') as any).given = 'by the opener' })])
  await popup.waitForURL('**/tools.html')
  await popup.waitForLoadState()
  await expect.poll(() => popup.evaluate(() => [(window as any).times, (window as any).loads, (window as any).given])).toEqual([1, 1, 'by the opener'])
})
