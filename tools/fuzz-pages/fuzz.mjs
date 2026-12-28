// Opens random pages whose HTML, CSS and scripts work on each other, and looks for what ends the browser:
// a failed check, a report of AddressSanitizer, 10 s without an answer, or more than 2 GB of memory.
//
//   node tools/fuzz-pages/fuzz.mjs BROWSER [--seeds FROM:TO] [--minutes N] [--jobs N] [--out DIR] [--reach]
//     --reach says at the end how many pages got a worker's answer, a loaded font and so on
//   node tools/fuzz-pages/fuzz.mjs BROWSER --replay PAGE.html [--times N]     opens one page and says what happens
//   node tools/fuzz-pages/fuzz.mjs BROWSER --shrink PAGE.html [--kind REGEXP]   writes PAGE.min.html
//
// The first page of each finding is kept in DIR (/tmp/fuzz-pages). The seed also stands in the page itself
// and decides what the driver does to it, so the file is all it takes to see the problem again.
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import { execFile } from 'node:child_process'
import path from 'node:path'
import { pathToFileURL } from 'node:url'
import { parseArgs } from 'node:util'
import { Browser, HANG_MS } from './browser.mjs'
import { dice, makePage } from './page.mjs'

const { values: opt, positionals } = parseArgs({ allowPositionals: true, options: {
  seeds: { type: 'string', default: '1:1000000' }, minutes: { type: 'string', default: '5' }, jobs: { type: 'string', default: '2' }, out: { type: 'string', default: '/tmp/fuzz-pages' },
  replay: { type: 'string' }, shrink: { type: 'string' }, times: { type: 'string', default: '3' }, kind: { type: 'string' }, capture: { type: 'boolean' }, reach: { type: 'boolean' } } })
const EXE = positionals[0]
mkdirSync(opt.out, { recursive: true })

/// Every interface of the page's global object with its members, so that new ones are found by themselves.
async function members() {
  const browser = new Browser(EXE)
  const page = await browser.open()
  const expression = `(() => {
    const out = {}, skip = /^(constructor|reload|assign|replace|close|print|alert|confirm|prompt|then)$/, language = new Set(['Object', 'Function', 'Window'])
    for (const name of Object.getOwnPropertyNames(window)) {
      // By name first: reading localStorage of about:blank is refused.
      if (!/^[A-Z]/.test(name)) continue
      const face = window[name]
      if (typeof face !== 'function' || !face.prototype || face.prototype[Symbol.toStringTag] !== name || /^(Promise|Map|Set|WeakMap|WeakSet|BigInt|Symbol|DataView|ArrayBuffer|Iterator|.*Stack|WeakRef|FinalizationRegistry|Location)$/.test(name)) continue
      const list = Object.entries(Object.getOwnPropertyDescriptors(face.prototype)).filter(([k]) => !skip.test(k) && !/^on/.test(k) && !/^[A-Z_]+$/.test(k))
        .map(([k, d]) => ({ name: k, how: typeof d.value === 'function' ? 'call' : d.set ? 'set' : 'get' }))
      if (list.length) out[name] = list
    }
    return out
  })()`
  const { result, exceptionDetails: failed } = await page.send('Runtime.evaluate', { expression, returnByValue: true })
  browser.kill('done')
  if (failed || !result.value) throw new Error(`can't list the browser's interfaces: ${failed?.exception?.description ?? failed?.text ?? JSON.stringify(result)}`)
  return result.value
}

/// What a driver does to the page, which follows from its seed.
async function visit(browser, file, seed) {
  const { roll, pick } = dice(seed ^ 0x5eed)
  const page = await browser.open(300 + roll(900), 200 + roll(700))
  const ask = async (method, params) => { try { await page.send(method, params) } catch (e) { if (browser.end) throw e } }
  await ask('Page.navigate', { url: pathToFileURL(file).href })
  const mouse = (type, more) => ask('Input.dispatchMouseEvent', { type, x: roll(900), y: roll(700), button: 'none', ...more })
  const steps = [
    () => ask('Page.captureScreenshot', { format: 'png' }), () => ask('Page.captureScreenshot', { format: 'jpeg', captureBeyondViewport: true }),
    () => mouse('mouseMoved'), async () => { const at = { x: roll(900), y: roll(700), button: 'left', clickCount: 1 }; await mouse('mousePressed', at); if (roll(2)) await mouse('mouseMoved', { buttons: 1 }); await mouse('mouseReleased', at) },
    () => mouse('mouseWheel', { deltaX: pick([0, 30, -1e9]), deltaY: pick([100, 1000, -50, 1e9]) }),
    () => ask('Emulation.setDeviceMetricsOverride', { width: pick([1, 320, 800, 1500]), height: pick([1, 200, 700]), deviceScaleFactor: pick([1, 1, 2]), mobile: false }),
    async () => { const key = pick(['Tab', 'Enter', 'ArrowDown', 'Backspace', 'Escape', 'a', ' ', 'End']); await ask('Input.dispatchKeyEvent', { type: 'keyDown', key, code: key, text: key.length === 1 ? key : undefined }); await ask('Input.dispatchKeyEvent', { type: 'keyUp', key, code: key }) },
    () => ask('Input.insertText', { text: pick(['x', 'é\u{1f600}', '']) }), () => ask('Page.getLayoutMetrics', {}),
    () => ask('Runtime.evaluate', { expression: `S(()=>X(${roll(1e9)}))` }), () => ask('Runtime.evaluate', { expression: `S(()=>scrollBy(0,${pick([100, -50, 1e9])}))` }),
    () => new Promise(r => setTimeout(r, 20)),
  ]
  await ask('Page.captureScreenshot', { format: 'png' })
  for (let i = 0; i < 14; i++) await pick(steps)()
  await ask('Page.captureScreenshot', { format: 'png' })
  if (opt.reach) {
    const { result } = await page.send('Runtime.evaluate', { expression: 'survey()', returnByValue: true }).catch(e => { if (browser.end) throw e; return {} })
    for (const [k, v] of Object.entries(result?.value ?? {})) reach[k] = [(reach[k]?.[0] ?? 0) + 1, (reach[k]?.[1] ?? 0) + v]
  }
  await page.close()
}
/// How many pages got to something, and how often.
const reach = {}

/// One line that names a finding: the kind of end and the innermost place in our code.
function name(end, err) {
  const asan = /AddressSanitizer: ([\w-]+)/.exec(err)
  if (asan) return `asan ${asan[1]} ${err.split('\n').filter(l => /^\s+#\d+/.test(l)).slice(0, 6).map(l => l.replace(/^\s+#\d+ 0x\w+ (in )?/, '').replace(/ \(.*/, '')).join(' < ')}`
  if (end.kind !== 'crash') return `${end.kind} ${end.detail.replace(/\d+ MB/, '')}`
  const line = err.split('\n').find(l => /trap|panic|overflow|out of|assert|fatal|check failed/i.test(l)) ?? err.split('\n').filter(Boolean).pop() ?? ''
  return `${end.detail} ${line}`.slice(0, 300)
}

const seedOf = html => Number(/<!-- seed (\d+)/.exec(html)?.[1] ?? 1)

/// What happens to a page alone in a new process: a name, or null.
async function alone(file, times = 1) {
  for (let i = 0; i < times; i++) {
    const browser = new Browser(EXE)
    try { await visit(browser, file, seedOf(readFileSync(file, 'utf8'))) } catch (e) { if (!browser.end && browser.child.exitCode === null) { browser.kill('harness', String(e)) } }
    const end = browser.end
    if (!end) browser.kill('done')
    await browser.closed
    if (end) return { name: name(end, browser.err), err: browser.err }
  }
  return null
}

async function shrink(file, wanted, times) {
  const small = file.replace(/(\.min)?\.html$/, '.min.html'), trial = file.replace(/\.html$/, `.${process.pid}.trial.html`)
  const still = async html => { writeFileSync(trial, html); const r = await alone(trial, times); return r !== null && (new RegExp(wanted).test(r.name)) }
  let html = readFileSync(file, 'utf8')
  wanted ??= (await alone(file, 10))?.name.replace(/[^\w ]/g, '.')
  if (!wanted) return console.log('the page does nothing wrong')
  // Whole lines first, then what stands between brackets and semicolons.
  for (const cut of [/(?<=\n)/, /(?<=[;{}>])|(?=[<])/, /(?<=[,;(){}> ])/]) {
    let parts = html.split(cut)
    for (let size = Math.ceil(parts.length / 2); size >= 1; size = size === 1 ? 0 : Math.ceil(size / 2)) {
      for (let i = 0; i < parts.length;) {
        const without = [...parts.slice(0, i), ...parts.slice(i + size)]
        if (await still(without.join(''))) parts = without
        else i += size
      }
    }
    html = parts.join('')
    writeFileSync(small, html)
    console.log(`${html.length} bytes left`)
  }
  console.log(`${wanted}\n${small}\n${html}`)
}

async function search() {
  const api = await members()
  const [from, to] = opt.seeds.split(':').map(Number)
  const until = Date.now() + Number(opt.minutes) * 60_000
  const found = new Map()
  let seed = from, pages = 0
  const note = (key, s, html, err) => {
    const f = found.get(key) ?? { count: 0, seeds: [] }
    found.set(key, f)
    f.count++
    if (f.seeds.length < 8) { f.seeds.push(s); writeFileSync(path.join(opt.out, `${s}.html`), html); writeFileSync(path.join(opt.out, `${s}.txt`), key + '\n' + err) }
    if (f.count === 1) console.log(`seed ${s}: ${key}`)
  }
  const worker = async () => {
    let browser = null, opened = 0
    while (seed < to && Date.now() < until) {
      const s = seed++
      const html = makePage(s, api), file = path.join(opt.out, `${s}.html`)
      writeFileSync(file, html)
      if (opt.capture) await new Promise(done => {
        execFile(EXE, ['capture', file, '--out', `${file}.d`, '--full-page', '--wait', 'load', '--timeout', '9000'], { timeout: 2 * HANG_MS, killSignal: 'SIGKILL', maxBuffer: 1e8 }, (e, _, err) => {
          if (e && ![3, 4].includes(e.code)) note(name({ kind: e.killed ? 'hang' : 'crash', detail: `capture ${e.code ?? e.signal}` }, err), s, html, err)
          done()
        })
      })
      else {
        browser ??= new Browser(EXE)
        const started = Date.now()
        try { await visit(browser, file, s) } catch (e) { if (!browser.end) await Promise.race([browser.closed, new Promise(r => setTimeout(r, 1000))]); if (!browser.end) browser.kill('harness', String(e)) }
        const took = Date.now() - started
        if (browser.end) { await browser.closed; note(name(browser.end, browser.err), s, html, browser.err); browser = null; opened = 0 }
        else if (took > 5000) note('slow page', s, html, `${took} ms`)
        // A new process now and then, so that a leak isn't blamed on the page that comes last.
        else if (++opened % 200 === 0) { console.log(`${opened} pages in one process, ${Math.round(browser.rss() / 1e6)} MB`); browser.kill('done'); await browser.closed; browser = null; opened = 0 }
      }
      pages++
      if (![...found.values()].some(f => f.seeds.includes(s))) try { (await import('node:fs')).rmSync(file, { force: true }); (await import('node:fs')).rmSync(`${file}.d`, { force: true, recursive: true }) } catch {}
    }
    browser?.kill('done')
  }
  await Promise.all(Array.from({ length: Number(opt.jobs) }, worker))
  console.log(`\n${pages} pages, seeds ${from} to ${seed}`)
  for (const [k, [n, times]] of Object.entries(reach).sort((a, b) => b[1][0] - a[1][0])) console.log(`${String(n).padStart(6)} pages, ${times} times: ${k}`)
  for (const [key, f] of [...found].sort((a, b) => b[1].count - a[1].count)) console.log(`${String(f.count).padStart(5)}  ${key}\n       seeds ${f.seeds.join(' ')}`)
}

if (opt.replay) { const r = await alone(opt.replay, Number(opt.times)); console.log(r ? `${r.name}\n${r.err.slice(0, 6000)}` : 'nothing') }
else if (opt.shrink) await shrink(opt.shrink, opt.kind, Number(opt.times))
else await search()
process.exit(0)
