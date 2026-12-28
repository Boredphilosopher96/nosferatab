// Notes what each test looks at, for reporter.mjs. docs/affected-tests.md tells how to use it.
//
//   import { test as base, expect } from '@playwright/test'
//   import { watched } from './affected/affected.mjs'
//   export const test = watched(base)   // and your own fixtures on top of it
//
// Does nothing unless the reporter is on. Whatever it can't follow becomes a problem, and a test with a problem always runs.
import fs from 'node:fs'
import path from 'node:path'
import { get, hash, pagePrint } from './looks.mjs'

const made = new WeakMap() // By browser, the contexts whose work belongs to no test yet.
const loaded = new Set() // The scripts that this worker's tests ran.

export function watched(base) {
  const dir = process.env.NOSFERATAB_AFFECTED_DIR
  if (!dir) return base
  return base.extend({
    browser: [async ({ browser }, use, info) => {
      if (!made.has(browser)) {
        const open = new Set(), was = browser.newContext.bind(browser)
        made.set(browser, open)
        browser.newContext = async (...a) => { const c = await was(...a); open.add(c); return c }
      }
      await use(browser)
      // The reporter read the scripts before the first test. If they are still the same now, the tests had these too. Asking the
      // browser for the text of each script in each test would make a suite a fifth slower.
      const isInsecure = !!info.project.use.ignoreHTTPSErrors
      const scripts = await Promise.all([...loaded].map((u) => get(u, isInsecure).then((r) => [u, hash(r.text)], () => [u, ''])))
      fs.writeFileSync(path.join(dir, `worker-${info.workerIndex}.json`), JSON.stringify(Object.fromEntries(scripts)))
    }, { scope: 'worker' }],

    page: async ({ page, browser }, use, info) => {
      const context = page.context(), open = made.get(browser)
      const problems = new Set(), waits = [], pages = {}, styles = new Set(), scripts = new Set()
      open?.delete(context)
      const session = await context.newCDPSession(page)
      // Chromium forgets what ran when the document goes, Nosferatab doesn't.
      const isOurs = await session.send('Nosferatab.fillSecret', { part: '?' }).then(() => false, (e) => !/wasn't found/.test(e.message))
      await session.send('Profiler.enable')
      await session.send('Profiler.startPreciseCoverage', { callCount: false, detailed: false })
      if (page.url() !== 'about:blank' || context.pages().length > 1) problems.add('a page that was used before the notes began')
      let documents = 0
      context.on('page', () => problems.add('a second page'))
      context.on('serviceworker', () => problems.add('a service worker'))
      page.on('close', () => problems.add('it closes its page'))
      page.on('crash', () => problems.add('the page crashed'))
      page.on('response', (r) => {
        const q = r.request(), type = q.resourceType(), url = r.url()
        if (type === 'stylesheet') styles.add(url)
        if (type === 'script') scripts.add(url)
        if (type !== 'document' || !/^https?:/.test(url)) return
        const isMain = q.frame() === page.mainFrame()
        if (isMain && r.status() >= 300 && r.status() < 400) { pages[url] = pagePrint(r.status(), r.headers().location ?? ''); return }
        if (isMain) documents++
        else if (new URL(url).origin !== new URL(page.url()).origin) problems.add('a frame of another site')
        if (q.method() !== 'GET') problems.add('a form that loads a page')
        waits.push(r.text().then((t) => {
          const print = pagePrint(r.status(), t)
          if (pages[url] !== undefined && pages[url] !== print) problems.add('a page that changed while the test ran')
          pages[url] = print
        }, () => problems.add("a page's text that couldn't be read")))
      })
      await use(page)
      let ran = []
      try { ran = (await session.send('Profiler.takePreciseCoverage')).result } catch { problems.add("what ran couldn't be read") }
      await Promise.all(waits)
      if (documents > 1 && !isOurs) problems.add('a second document, and this browser forgets what ran in the first')
      if (open?.size) problems.add('another browser context')
      const parts = ran.filter((s) => /^https?:/.test(s.url)).map(({ url, functions }) => ({
        url, functions: functions.map((f) => [f.ranges[0].startOffset, f.ranges[0].endOffset, f.ranges[0].count > 0 ? 1 : 0]),
      }))
      for (const s of parts) if (pages[s.url] === undefined) loaded.add(s.url)
      const text = JSON.stringify({ worker: info.workerIndex, pages, styles: [...styles], requested: [...scripts], scripts: parts, problems: [...problems] })
      fs.writeFileSync(path.join(dir, `${info.testId}-${info.retry}-${info.repeatEachIndex}.json`), text)
    },
  })
}
