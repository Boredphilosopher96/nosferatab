// Changes random pages step by step and holds each against a page built from nothing with the same document,
// style sheets and state: boxes, computed styles, what lies under a point, and pixels. Also holds
// querySelectorAll, querySelector, matches and closest against a plain walk.
//
//   node tools/fuzz-pages/same.mjs BROWSER [--seeds FROM:TO] [--minutes N] [--out DIR] [--all] [--shadow]
//     --all keeps on after a difference, --shadow adds shadow trees, which the engine doesn't lay out yet
//   node tools/fuzz-pages/same.mjs BROWSER --replay FILE.json
//
// The first difference of each kind is shrunk and written to DIR (/tmp/same) as one JSON file: the document, the steps
// and the selectors. With CHROMIUM=1 the browser is a Chromium, to see whether the harness itself is right.
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import { parseArgs } from 'node:util'
import { Browser } from './browser.mjs'
import { dice, DECLARATIONS } from './page.mjs'

const { values: opt, positionals } = parseArgs({ allowPositionals: true, options: { seeds: { type: 'string', default: '1:100000000' }, minutes: { type: 'string', default: '5' }, out: { type: 'string', default: '/tmp/same' }, replay: { type: 'string' }, all: { type: 'boolean' }, 'no-pixels': { type: 'boolean' }, 'no-golden': { type: 'boolean' }, shadow: { type: 'boolean' } } })
const EXE = positionals[0]
mkdirSync(opt.out, { recursive: true })
const PAGE = path.join(opt.out, 'page.html')
writeFileSync(PAGE, `<!DOCTYPE html><html><head style="display:none!important"><meta charset=utf-8><script src="${pathToFileURL(path.join(path.dirname(fileURLToPath(import.meta.url)), 'same-page.js'))}"></script></head><body></body></html>`)

const words = s => s.split(' ')
const CLASSES = words('a b c d e f')
const TAGS = words('div div div div p span span b i ul ol li li table tr td section input textarea button details summary fieldset legend dialog svg rect g img slot h1')
const TEXTS = ['x', 'one two three four five six seven', 'word ', ' lead', ' ', 'a longer line of text that needs several lines', 'Ágp', '\u05d0\u05d1\u05d2 abc', 'new\nline', '\u4e2d\u6587']
const LENGTHS = words('0 1px 7px 20px 33.3px 50% 100% 10% 2em 1rem auto auto min-content max-content fit-content calc(50%-3px) 5vw var(--n)').map(l => l.replace('%-', '% - '))
const VALUES = {
  display: words('block inline inline-block flex inline-flex grid inline-grid none contents table table-row table-cell list-item flow-root'), position: words('static relative absolute fixed sticky'), float: words('left right none'), clear: words('both left none'), overflow: words('auto hidden visible scroll clip'),
  'flex-direction': words('row column row-reverse column-reverse'), 'flex-wrap': words('wrap nowrap wrap-reverse'), flex: ['1', '0 0 20px', '2 1 0', 'none'], 'align-items': words('center flex-end baseline stretch'), 'justify-content': words('center space-between flex-end'), order: words('-1 0 1'), 'align-self': words('auto center flex-start'),
  'grid-template-columns': ['1fr 1fr', 'repeat(auto-fill, minmax(30px, 1fr))', 'auto 40px', 'none', 'subgrid'], 'grid-column': ['span 2', 'auto', '1 / -1', '2'], 'grid-auto-flow': ['row', 'column', 'dense'], gap: words('0 3px 5%'), 'white-space': words('normal nowrap pre pre-wrap'), 'text-align': words('left center right justify'), direction: words('ltr rtl'), 'writing-mode': words('horizontal-tb vertical-rl vertical-lr'),
  'font-size': words('10px 14px 20px 150% smaller 0'), 'line-height': words('normal 1 20px 2'), 'font-weight': words('400 700'), 'vertical-align': words('baseline top middle super 5px'), 'text-indent': words('0 9px'), 'letter-spacing': words('0 2px'), 'text-transform': words('none uppercase capitalize'), 'font-family': ['Arial', 'monospace', 'serif'],
  color: words('red green currentcolor var(--c) #123456'), background: ['red', 'none', 'linear-gradient(red, blue)', 'rgba(0,0,255,.3)', 'var(--c)'], opacity: words('1 .5 .999'), visibility: words('visible hidden collapse'), transform: ['none', 'translate(5px, 10%)', 'rotate(10deg)', 'scale(.5)'], 'z-index': words('auto 0 1 -1'), 'box-shadow': ['none', '0 0 3px red'], filter: ['none', 'blur(1px)', 'opacity(.5)'], 'clip-path': ['none', 'inset(3px)'], 'will-change': ['auto', 'transform'],
  border: ['none', '1px solid', '3px double blue'], 'border-radius': words('0 4px'), 'box-sizing': words('border-box content-box'), outline: ['none', '1px solid'], 'list-style': ['none', 'decimal', 'inside disc', 'square'], 'counter-increment': ['none', 'c', 'c 2'], 'counter-reset': ['none', 'c', 'c 3'], content: ['"x"', 'counter(c)', 'attr(class)', 'none', 'normal'], quotes: ['auto', '"<" ">"'],
  'container-type': words('normal inline-size size'), contain: words('none paint layout size style strict content'), 'content-visibility': words('visible hidden auto'), zoom: words('1 1.5 .8'), 'column-count': words('auto 2'), 'aspect-ratio': ['auto', '2 / 1'], 'border-collapse': words('collapse separate'), 'table-layout': words('auto fixed'), 'caption-side': words('top bottom'),
  'text-overflow': words('clip ellipsis'), '-webkit-line-clamp': words('none 2'), 'text-decoration': words('none underline'), 'pointer-events': words('auto none'), animation: ['none', 'k 1s -.5s paused linear', 'k 2s -.3s paused linear both', 'q 1s -.7s paused linear'], all: words('unset initial revert inherit'), translate: ['none', '3px 4px'], perspective: ['none', '100px'], 'mix-blend-mode': words('normal multiply'), isolation: words('auto isolate'), 'object-fit': words('fill contain'), 'text-shadow': ['none', '1px 1px blue'], resize: words('none both'), 'scrollbar-width': words('auto none thin'), 'scrollbar-gutter': words('auto stable'), 'overflow-wrap': words('normal anywhere'), 'word-break': words('normal break-all'), 'user-select': words('auto none'),
}
for (const p of words('width height min-width max-width min-height max-height margin margin-top margin-left margin-bottom padding padding-left padding-top top left right bottom inset flex-basis')) VALUES[p] = LENGTHS.concat(p.startsWith('margin') ? ['-5px'] : [])
Object.assign(VALUES, { '--n': words('5px 40px 2em 10%'), '--c': words('red blue var(--b)'), '--a': words('1 2 x'), '--b': ['green', 'var(--a)'] })
const PROPERTIES = Object.keys(VALUES)

function makeCase(seed) {
  const { roll, pick } = dice(seed)
  let next = 1
  const golden = !opt['no-golden'] && roll(4) === 0
  const declaration = () => {
    if (golden && roll(3) === 0) { const d = pick(DECLARATIONS); if (!/animation|transition|\/ 3|url\(|view-timeline|scroll-timeline/.test(d)) return [d.slice(0, d.indexOf(':')), d.slice(d.indexOf(':') + 1)] }
    const p = pick(PROPERTIES)
    return p === 'all' && roll(4) ? ['color', 'red'] : [p, pick(VALUES[p])]
  }
  const block = () => Array.from({ length: 1 + roll(4) }, () => declaration().join(':')).join(';')
  const simple = depth => pick([
    () => ['class', pick(CLASSES)], () => ['class', pick(CLASSES)], () => ['class', pick(CLASSES)], () => ['tag', pick([...TAGS, '*'])], () => ['id', 'i' + roll(4)], () => ['attr', pick(['title', 'class', 'id', 'data-x']), pick(['', '=', '~=', '^=', '$=', '*=', '|=']), pick(['a', 'b', 'i1', 'x', 'x-y', ''])],
    () => ['nth', pick([0, 1, 2, 3, -1, -2]), roll(5) - 1, depth < 1 && roll(3) === 0 ? list(depth + 1) : null], () => ['nthLast', pick([0, 1, 2]), roll(3), depth < 1 && roll(4) === 0 ? list(depth + 1) : null], () => ['nthType', pick([0, 1, 2]), 1 + roll(3)], () => ['only'], () => ['empty'], () => ['root'], () => ['checked'], () => ['disabled'],
    ...(depth < 2 ? [() => [pick(['not', 'is', 'where']), list(depth + 1)], () => ['has', Array.from({ length: 1 + roll(2) }, () => [pick([' ', ' ', '>', '+', '~']), part(2)])]] : []),
  ])()
  const part = depth => { const p = Array.from({ length: roll(3) ? 1 : 2 }, () => simple(depth)); const tag = p.filter(s => s[0] === 'tag').slice(0, 1); return [...tag, ...p.filter(s => s[0] !== 'tag')] }
  const complex = depth => Array.from({ length: roll(3) + (depth ? 0 : 1) || 1 }, (_, i) => [i ? pick([' ', ' ', '>', '+', '~']) : '', part(depth)])
  const list = depth => Array.from({ length: roll(4) ? 1 : 2 }, () => complex(depth))
  // Those that the browser answers from its lists of names.
  const named = () => pick([['class', pick(CLASSES)], ['class', pick(CLASSES)], ['tag', pick(TAGS)], ['id', 'i' + roll(4)]])
  const names = () => Array.from({ length: roll(3) ? 1 : 2 }, () => Array.from({ length: 1 + roll(3) }, (_, i) => [i ? pick([' ', ' ', '>', '+', '~']) : '', [named(), ...(roll(3) ? [] : [['class', pick(CLASSES)]])].sort((a, b) => (b[0] === 'tag') - (a[0] === 'tag'))]))
  // Most rules should match something, and what matches should change.
  const likely = () => pick([() => '.' + pick(CLASSES), () => '.' + pick(CLASSES), () => pick(TAGS), () => `.${pick(CLASSES)} .${pick(CLASSES)}`, () => `.${pick(CLASSES)}${pick(['>', '+', '~', ' '])}*`, () => `*:${pick(['first-child', 'last-child', 'nth-child(2n)', 'empty', 'only-child', 'first-of-type', `not(.${pick(CLASSES)})`, `has(> .${pick(CLASSES)})`, `has(+ *)`, 'disabled', 'checked'])}`, () => `body ${pick(TAGS)}`, () => `[title]`])()
  const selector = () => roll(5) ? likely() : write(list(0))
  const styled = () => selector() + pick(['', '', '', '', '', '', '::before', '::after', '::first-letter', '::first-line', '::marker', ':hover', ':focus', ':focus-within', '::placeholder', '::selection'])
  const rule = (depth = 0) => {
    const which = depth > 1 ? 0 : roll(24)
    if (which < 15) return `${depth ? selector() : styled()}{${block()}}`
    return [() => `@media (min-width:${pick([200, 300, 400])}px){${rule(depth + 1)}}`, () => `@container (min-width:${pick([20, 60, 150])}px){${rule(depth + 1)}}`, () => `@layer ${pick(['x', 'y'])}{${rule(depth + 1)}}`, () => `@supports (display:grid){${rule(depth + 1)}}`,
      () => `@keyframes ${pick(['k', 'q'])}{from{${block()}}to{${block()}}}`, () => `.${pick(CLASSES)}{${block()};&.${pick(CLASSES)}{${block()}} > .${pick(CLASSES)}{${block()}}}`, () => `@property --n{syntax:"<length>";inherits:${pick(['true', 'false'])};initial-value:3px}`, () => `@scope (.${pick(CLASSES)}) to (.${pick(CLASSES)}){:scope{${block()}} .${pick(CLASSES)}{${block()}}}`, () => `.${pick(CLASSES)}{${pick(PROPERTIES)}:${pick(LENGTHS)} !important}`][which - 15]()
  }
  // All text is in one of the two, so that a sheet in a shadow tree has something of its own to say.
  const inner = () => pick([`:host{${block()}}`, `:host(.${pick(CLASSES)}){${block()}}`, `::slotted(*){${block()}}`, `::slotted(.${pick(CLASSES)}){${block()}}`, `slot{${block()}}`, `.${pick(CLASSES)}{${block()}}`])
  const attrs = () => { const a = []; if (roll(3)) a.push(['class', Array.from({ length: 1 + roll(3) }, () => pick(CLASSES)).join(' ')]); if (roll(5) === 0) a.push(['style', block()]); if (roll(6) === 0) a.push(['id', 'i' + roll(4)]); if (roll(8) === 0) a.push(other()); return a }
  const other = () => pick([['title', pick(['a', 'b', 'x-y'])], ['data-x', pick(['x', 'b'])], ['hidden', ''], ['dir', pick(['rtl', 'ltr', 'auto'])], ['disabled', ''], ['open', ''], ['type', pick(['checkbox', 'radio', 'text', 'range', 'button'])], ['colspan', '2'], ['rowspan', '2'], ['width', '30'], ['height', '20'], ['viewBox', '0 0 10 10'], ['start', '3'], ['value', '5'], ['placeholder', 'type here'], ['slot', 's'], ['popover', 'manual'], ['lang', 'de'], ['rows', '3'], ['contenteditable', 'true'], ['tabindex', '0'], ['inert', '']])
  const shadow = depth => [{ tag: 'style', id: next++, attrs: [], kids: [{ text: inner() + inner() }] }, ...nodes(2), { tag: 'slot', id: next++, attrs: [], kids: roll(2) ? [{ text: 'fallback' }] : [] }, ...(roll(2) ? [{ tag: 'slot', id: next++, attrs: [['name', 's']], kids: [] }] : [])]
  const element = depth => {
    const tag = pick(TAGS), d = { tag, svg: tag === 'svg' || tag === 'rect' || tag === 'g', id: next++, attrs: attrs(), kids: [] }
    if (/^(input|img|rect)$/.test(tag)) return d
    if (tag === 'textarea') { d.kids = [{ text: pick(TEXTS) }]; return d }
    if (opt.shadow && /^(div|p|span|section|h1)$/.test(tag) && roll(12) === 0) d.shadow = shadow(depth)
    d.kids = nodes(depth)
    return d
  }
  const nodes = depth => depth > 3 ? [{ text: pick(TEXTS) }] : Array.from({ length: roll(4) }, () => roll(3) ? element(depth + 1) : { text: pick(TEXTS) })
  const doc = { head: Array.from({ length: 1 + roll(3) }, () => ({ tag: 'style', id: next++, attrs: [], kids: [{ text: Array.from({ length: 3 + roll(10) }, () => rule()).join('\n') }] })), body: { id: next++, attrs: [], kids: [element(0), ...nodes(0), ...nodes(1)] } }
  const any = () => 1 + roll(next - 1), small = () => roll(12)
  const markup = d => d.text !== undefined ? d.text : `<${d.tag}${d.attrs.map(([k, v]) => ` ${k}="${v.replaceAll('"', "'")}"`).join('')}>${d.kids.map(markup).join('')}</${d.tag}>`
  const change = () => pick([
    () => ['attr', any(), 'class', pick([null, '', pick(CLASSES), `${pick(CLASSES)} ${pick(CLASSES)}`])], () => ['toggle', any(), pick(CLASSES)], () => ['toggle', any(), pick(CLASSES)], () => ['toggle', any(), pick(CLASSES)], () => ['attr', any(), 'style', roll(4) ? block() : null], () => ['prop', any(), ...declaration()], () => ['prop', any(), ...declaration()], () => { const [k, v] = other(); return ['attr', any(), k, roll(3) ? v : null] }, () => ['attr', any(), 'id', pick([null, 'i' + roll(4)])],
    () => ['text', any(), small(), pick(TEXTS)], () => ['text', any(), small(), pick(TEXTS)], () => ['splice', any(), small(), roll(6)], () => ['normalize', any()], () => ['remove', any()], () => ['move', any(), any(), small()], () => ['move', any(), any(), small()], () => ['insert', any(), small(), element(2)], () => ['insert', any(), small(), element(3)], () => ['insert', any(), small(), { text: pick(TEXTS) }], () => ['html', any(), markup(element(2))], () => ['empty', any()],
    () => ['slot', any(), pick(['', 's'])], ...(opt.shadow ? [() => ['shadow', any(), shadow(3)]] : []), () => ['addRule', small(), small(), rule()], () => ['addRule', small(), small(), rule()], () => ['dropRule', small(), small()], () => ['setRule', small(), small(), ...declaration()], () => ['setRule', small(), small(), ...declaration()], () => ['select', small(), small(), selector()], () => ['sheet', small(), rule() + rule()], () => ['newSheet', rule() + rule()], () => ['dropSheet', small()], () => ['disable', small(), roll(2) === 1], () => ['media', small(), pick(['', 'print', '(min-width:300px)'])],
    () => ['check', any(), roll(2) === 1], () => ['value', any(), pick(['typed', '', '7'])], () => ['focus', any()], () => ['blur'], () => ['popover', any(), roll(3) > 0], () => ['modal', any(), roll(3) > 0], () => ['scroll', any(), pick([0, 5]), pick([0, 10, 1000])], () => ['size', pick([200, 299, 300, 401]), pick([150, 220])],
  ])()
  const steps = []
  for (let i = 0; i < 12; i++) { steps.push(change()); if (roll(2)) steps.push(roll(6) ? ['look', any(), roll(4)] : ['shot']) }
  return { doc, steps, queries: Array.from({ length: 10 }, (_, i) => { const l = i % 2 ? list(0) : names(); if (roll(8) === 0) l[0] = [['', [['scope']]], ...l[0].map(([c, p], i) => [i ? c : pick([' ', '>', '+', '~']), p])]; return { text: write(l), list: l } }) }
}

const nth = (a, b) => `${a}n${b < 0 ? b : '+' + b}`
const write = list => list.map(s => s.map(([comb, c]) => (comb === ' ' || comb === '' ? comb : ` ${comb} `) + c.map(writeOne).join('')).join('')).join(', ')
const writeOne = ([what, ...a]) => ({ tag: () => a[0], id: () => '#' + a[0], class: () => '.' + a[0], attr: () => a[1] ? `[${a[0]}${a[1]}"${a[2]}"]` : `[${a[0]}]`, nth: () => `:nth-child(${nth(a[0], a[1])}${a[2] ? ` of ${write(a[2])}` : ''})`, nthLast: () => `:nth-last-child(${nth(a[0], a[1])}${a[2] ? ` of ${write(a[2])}` : ''})`, nthType: () => `:nth-of-type(${nth(a[0], a[1])})`, only: () => ':only-child', has: () => `:has(${a[0].map(([comb, c]) => `${comb} ${c.map(writeOne).join('')}`).join(', ')})`, not: () => `:not(${write(a[0])})`, is: () => `:is(${write(a[0])})`, where: () => `:where(${write(a[0])})` })[what]?.() ?? ':' + what

let browser = null
async function open(size) {
  browser.used++
  const page = await browser.open(...size)
  page.run = async expression => { const { result, exceptionDetails: x } = await page.send('Runtime.evaluate', { expression, returnByValue: true }); if (x) throw new Error(`in the page: ${x.exception?.description ?? x.text}`); return result.value }
  page.shot = async () => (await page.send('Page.captureScreenshot', { format: 'png' })).data
  page.size = (width, height) => page.send('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 1, mobile: false })
  await page.size(...size)
  await page.send('Page.navigate', { url: pathToFileURL(PAGE).href })
  while (await page.run('document.readyState + typeof build') !== 'completefunction') await new Promise(r => setTimeout(r, 2))
  return page
}

/// What differs first after the steps, or null: `{ kind, detail }`.
async function check({ doc, steps, queries }, every = true) {
  let size = [300, 220]
  if (!browser || browser.end || browser.used > 400) { browser?.kill('done'); browser = new Browser(EXE); browser.used = 0 }
  let kept = null, fresh = null
  try {
    kept = await open(size)
    await kept.run(`build(${JSON.stringify(doc)})`)
    for (let i = 0; i < steps.length; i++) {
      const s = steps[i]
      if (s[0] === 'size') { size = s.slice(1); await kept.size(...size) } else if (s[0] === 'shot') await kept.shot()
      else { const wrong = await kept.run(`step(${JSON.stringify(s)})`); if (wrong && process.env.DEBUG > 1) console.log(s[0], wrong) }
      if (i + 1 < steps.length && !(every && i % 8 === 7)) continue
      const wrong = await kept.run(`find(${JSON.stringify(queries)})`)
      if (wrong) return { kind: 'selector', detail: wrong, at: i }
      const state = await kept.run('state()'), haveText = await kept.run('JSON.stringify(look())'), havePixels = opt['no-pixels'] ? '' : await kept.shot()
      fresh = await open(size)
      await fresh.run(`build(${JSON.stringify(state)})`)
      const built = await fresh.run('state()')
      if (JSON.stringify(built) !== JSON.stringify(state)) { if (process.env.DEBUG) { const a = JSON.stringify(state), b = JSON.stringify(built); let i = 0; while (a[i] === b[i]) i++; console.log(`can't build this state again\n  ${a.slice(Math.max(0, i - 80), i + 60)}\n  ${b.slice(Math.max(0, i - 80), i + 60)}`) } same.unbuilt++; await fresh.close(); fresh = null; continue }
      same.compared++
      const wantText = await fresh.run('JSON.stringify(look())'), wantPixels = opt['no-pixels'] ? '' : await fresh.shot()
      await fresh.close()
      fresh = null
      const have = haveText === wantText ? {} : JSON.parse(haveText), want = haveText === wantText ? {} : JSON.parse(wantText)
      const odd = [...new Set([...Object.keys(have), ...Object.keys(want)])].filter(k => have[k] !== want[k])
      if (odd.length) {
        // Computed styles come before what follows from them.
        const style = odd.find(k => !/ (rects|sizes)$|^hit/.test(k) && !/(width|height|size|origin|inset.*|margin.*|padding.*|top|left|right|bottom|columns|rows|transform|perspective-origin)$/.test(k))
        const first = style ?? odd[0]
        return { kind: style ? `style ${style.split(' ').pop()}` : /rects|sizes/.test(first) ? 'boxes' : first.startsWith('hit') ? 'hit' : 'used values', detail: odd.slice(0, 12).map(k => `${k}: ${have[k]}, from nothing ${want[k]}`).join('\n') + `\n${odd.length} differ`, at: i }
      }
      if (havePixels !== wantPixels) { writeFileSync(path.join(opt.out, 'kept.png'), havePixels, 'base64'); writeFileSync(path.join(opt.out, 'fresh.png'), wantPixels, 'base64'); return { kind: 'pixels', detail: 'pixels differ', at: i } }
    }
  } catch (e) { if (browser.end) { await browser.closed; const end = { kind: `end ${browser.end.kind}`, detail: `${browser.end.detail}\n${browser.err.slice(0, 3000)}`, at: steps.length }; browser = null; return end } throw e } finally { if (browser && !browser.end) { await kept?.close().catch(() => {}); if (fresh) await fresh.close().catch(() => {}) } }
  return null
}
const same = { compared: 0, unbuilt: 0 }

/// The same difference with as little as possible.
async function shrink(c, found) {
  c = structuredClone(c)
  // The comparisons on the way looked at everything, which can matter too.
  c.steps = c.steps.slice(0, found.at + 1).flatMap((s, i) => i % 8 === 7 && i < found.at ? [s, ['look', 1, 4]] : [s])
  const kind = found.kind, still = async t => { try { return (await check(t, false))?.kind === kind } catch { return false } }
  if (!await still(c)) return c
  if (kind !== 'selector') c.queries = []; else for (let i = c.queries.length - 1; i >= 0; i--) { const t = { ...c, queries: c.queries.toSpliced(i, 1) }; if (await still(t)) c = t }
  const lists = (d, out) => { const down = (l, k) => { out.push([l, k]); for (const n of l[k] ?? []) if (n.kids) { down(n, 'kids'); if (n.shadow) down(n, 'shadow'); down(n, 'attrs') } }; down(d.doc, 'head'); down(d.doc.body, 'kids'); for (const s of d.steps) if (s[0] === 'insert' && s[3].kids) { down(s[3], 'kids'); down(s[3], 'attrs') } }
  for (let round = 0, better = true; better && round < 4; round++) {
    better = false
    for (let size = Math.ceil(c.steps.length / 2); size >= 1; size = size === 1 ? 0 : Math.ceil(size / 2)) for (let i = 0; i < c.steps.length;) { const t = { ...c, steps: c.steps.toSpliced(i, size) }; if (t.steps.length && await still(t)) { c = t; better = true } else i += size }
    for (let l = 0; ; l++) {
      let all = []; lists(c, all)
      if (l >= all.length) break
      for (let i = all[l][0][all[l][1]].length - 1; i >= 0; i--) { const t = structuredClone(c), there = []; lists(t, there); there[l][0][there[l][1]].splice(i, 1); if (await still(t)) { c = t; better = true } }
    }
    // Rules, declarations and words of all texts, wherever they stand.
    for (const cut of [/(?<=\n)/, /(?<=[;{}])/, /(?<= )/]) {
      const texts = (v, out, path = []) => { if (typeof v === 'string') out.push([path, v]); else if (v && typeof v === 'object') for (const k of Object.keys(v)) texts(v[k], out, [...path, k]); return out }
      for (const [where, text] of texts({ doc: c.doc, steps: c.steps }, [])) {
        if (/^(tag|0)$/.test(where.at(-1)) || where.at(-1) === '1' && where.includes('attrs') && !/[;{ ]/.test(text)) continue
        let parts = text.split(cut)
        for (let i = parts.length - 1; i >= 0 && parts.length > 1; i--) { const t = structuredClone(c); let o = t; for (const k of where.slice(0, -1)) o = o[k]; o[where.at(-1)] = parts.toSpliced(i, 1).join(''); if (await still(t)) { c = t; parts.splice(i, 1); better = true } }
      }
    }
  }
  return c
}

const show = c => `${c.doc.head.map(s => s.kids.map(k => k.text).join('')).join('\n--\n')}\n${JSON.stringify(c.doc.body.kids)}\n${c.steps.map(s => JSON.stringify(s)).join('\n')}`
if (opt.replay) { const found = await check(JSON.parse(readFileSync(opt.replay, 'utf8')), false); console.log(found ? `${found.kind}\n${found.detail}` : 'the same') } else {
  const [from, to] = opt.seeds.split(':').map(Number), until = Date.now() + Number(opt.minutes) * 60_000, seen = new Map()
  let seed = from, count = 0
  for (; seed < to && Date.now() < until; seed++, count++) {
    const c = makeCase(seed)
    const found = await check(c)
    if (count % 100 === 99) console.log(`${count + 1} pages, ${same.compared} comparisons`)
    if (!found) continue
    seen.set(found.kind, (seen.get(found.kind) ?? 0) + 1)
    if (seen.get(found.kind) > 1) { console.log(`seed ${seed}: ${found.kind} again, ${found.detail.split('\n')[0]}`); writeFileSync(path.join(opt.out, `${seed}.json`), JSON.stringify(c)); continue }
    const small = await shrink(c, found), last = await check(small, false)
    writeFileSync(path.join(opt.out, `${seed}.json`), JSON.stringify(small))
    console.log(`\nseed ${seed}: ${last?.kind} (${path.join(opt.out, `${seed}.json`)})\n${last?.detail ?? found.detail}\n${show(small)}`)
    if (!opt.all) break
  }
  console.log(`\n${count} pages, ${same.compared} comparisons, ${same.unbuilt} states that can't be built again. Seeds with differences: ${[...seen].map(([k, n]) => `${k} ${n}`).join(', ') || 'none'}`)
}
browser?.kill('done')
process.exit(0)
