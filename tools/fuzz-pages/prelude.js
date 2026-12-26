// Helpers for the generated statements. `left` bounds the work of one page, so that listeners which
// change the page can't keep it busy without an end.
let left = 1500; const pool = {}, kept = []
const at = (a, i) => a[Math.abs(i) % a.length]
function keep(v) {
  if (!v || typeof v !== 'object' && typeof v !== 'function') return v
  const list = pool[Object.prototype.toString.call(v).slice(8, -1)] ||= []
  list.length < 40 ? list.push(v) : list[left % 40] = v
  if (v.nodeType) kept.length < 200 ? kept.push(v) : kept[left % 200] = v
  if (typeof v.then === 'function') v.then(keep, () => {})
  return v
}
function S(f) {
  // Cloning into itself doubles a tree each time, which no browser survives for long.
  if (--left % 8 === 0 && document.getElementsByTagName('*').length > 4000) left = 0
  if (left < 0) return
  try { return keep(f()) } catch (e) {}
}
const $ = i => at(document.querySelectorAll('*'), i)
const N = i => kept.length && i % 3 ? at(kept, i) : i % 2 ? $(i) : at($(i).childNodes, i) || $(i)
const T = (tag, i) => { const a = document.getElementsByTagName(tag); return a.length && i % 4 ? at(a, i) : keep(document.createElement(tag)) }
const made = {
  Range: () => document.createRange(), Selection: () => getSelection(), Storage: () => localStorage, History: () => history,
  CSSStyleDeclaration: () => $(left).style, CSSStyleSheet: () => at(document.styleSheets, left), StyleSheetList: () => document.styleSheets,
  CSSRuleList: () => at(document.styleSheets, left).cssRules, MediaList: () => at(document.styleSheets, left).media,
  CanvasRenderingContext2D: () => T('canvas', left).getContext('2d'), NodeList: () => $(left).childNodes, HTMLCollection: () => $(left).children,
  DOMTokenList: () => $(left).classList, NamedNodeMap: () => $(left).attributes, Attr: () => at($(left).attributes, left), DOMStringMap: () => $(left).dataset,
  DOMRect: () => $(left).getBoundingClientRect(), DOMRectList: () => $(left).getClientRects(), Text: () => document.createTextNode('text'),
  Comment: () => document.createComment('c'), DocumentFragment: () => document.createDocumentFragment(), Document: () => document, HTMLDocument: () => document,
  ShadowRoot: () => $(left).shadowRoot || T('div', left).attachShadow({ mode: 'open' }), Window: () => window, Navigator: () => navigator, Screen: () => screen,
  TreeWalker: () => document.createTreeWalker($(left)), NodeIterator: () => document.createNodeIterator(document), Performance: () => performance,
  MutationObserver: () => new MutationObserver(l => l.forEach(keep)), ResizeObserver: () => new ResizeObserver(l => l.forEach(keep)),
  IntersectionObserver: () => new IntersectionObserver(l => l.forEach(keep)), Event: () => new Event('x', { bubbles: true, cancelable: true }),
  FontFaceSet: () => document.fonts, MediaQueryList: () => matchMedia('(min-width:500px)'), VisualViewport: () => visualViewport, Location: () => location,
  Element: () => $(left), HTMLElement: () => $(left), Node: () => N(left), SVGElement: () => T('svg', left), Crypto: () => crypto, SubtleCrypto: () => crypto.subtle,
  FontFace: () => new FontFace('f' + left % 3, F(left)), Worker: () => W('self'), BroadcastChannel: () => new BroadcastChannel('b'), Animation: () => $(left).animate([{ opacity: 0 }, { width: '9px' }], 50),
  Clipboard: () => navigator.clipboard, MessagePort: () => new MessageChannel().port1, StaticRange: () => new StaticRange({ startContainer: $(1), startOffset: 0, endContainer: $(2), endOffset: 0 }),
  StyleSheet: () => at(document.styleSheets, left), CSSRule: () => at(at(document.styleSheets, left).cssRules, left), CharacterData: () => document.createTextNode('data'),
}
function O(name, i) {
  const list = pool[name], have = list?.length && i % 5 ? at(list, i) : made[name] ? made[name]() : undefined
  return keep(have ?? new window[name](...at([[], ['x'], ['x', {}], [{}], [2, 2]], i)))
}
/// A real font, whole or broken off, as bytes for `new FontFace` or a url() for a rule.
const F = i => i % 4 ? Uint8Array.from(atob(FONTS[i % FONTS.length]), c => c.charCodeAt(0)).slice(0, i % 9 ? undefined : i % 5000).buffer : `url(data:font/woff2;base64,${FONTS[i % FONTS.length]})`
const A = i => `f${i % 3}`
/// A worker that runs `code`.
let workers = 0
const W = code => { if (++workers > 6) throw 1; const w = new Worker(URL.createObjectURL(new Blob([`onmessage=e=>{try{for(const p of e.ports)p.postMessage(e.data,p===e.ports[0]?[]:[p])}catch{};postMessage(e.data)};postMessage('up');try{${code}}catch{}`]))); w.onmessage = e => { keep(e); R('worker answered') }; w.onerror = () => R('worker failed'); return keep(w) }
/// Calls a random member of a random object, and says which on the console.
function X(seed) {
  let s = seed >>> 0; const r = n => (s = Math.imul(s ^ s >>> 15, 1 | s) + 0x6d2b79f5 >>> 0) % n
  const names = Object.keys(pool), name = names[r(names.length)], o = at(pool[name], r(99)), all = []
  for (let p = o; p && p !== Object.prototype; p = Object.getPrototypeOf(p)) for (const k of Object.getOwnPropertyNames(p)) if (!/^on|close|reload|assign|constructor/.test(k)) all.push([k, Object.getOwnPropertyDescriptor(p, k)])
  if (!all.length) return
  const [k, d] = all[r(all.length)], args = Array.from({ length: r(5) }, () => hostile(r(1e6)))
  if (typeof d.value === 'function') return d.value.apply(r(20) ? o : args[0], args)
  if (d.set && r(2)) return d.set.call(o, args[0])
  return d.get ? d.get.call(o) : d.value
}
function hostile(i) {
  const v = at([0, 1, -1, 2, 1e9, -1e9, 2 ** 31, 2 ** 32 - 1, 2 ** 53, 1e308, -1e308, NaN, Infinity, -Infinity, .5, null, undefined, true, '', 'x', 'div', '*', '\ud800', 'a'.repeat(5000), {}, [], [1, 2, 3], () => {}, Symbol.iterator, 10n, '1px', '<b>x</b>'], i)
  switch (i % 7) {
    case 0: return N(i)
    case 1: { const names = Object.keys(pool); return at(pool[at(names, i)] ?? [0], i) }
    case 2: return { valueOf() { S(() => N(i).remove()); return v }, toString() { S(() => $(i).innerHTML = '<i>x</i>'); return String(v) } }
    case 3: return new Proxy({}, { get: (t, k) => { S(() => N(i).textContent = 'gone'); return k === Symbol.toPrimitive ? () => v : k === Symbol.iterator ? undefined : v } })
  }
  return v
}
[document, document.documentElement].forEach(keep)

/// What the page has reached, which the driver adds up with --reach. `R('x')` counts one, `R('x', promise)` one when it is fulfilled.
const reached = {}
function R(name, v) { if (typeof v?.then === 'function') v.then(() => R(name), () => {}); else reached[name] = (reached[name] ?? 0) + 1; return v }
for (const [type, name] of Object.entries({ toggle: 'toggle event', close: 'dialog closed', animationend: 'animation ended', animationiteration: 'animation went round', transitionend: 'transition ended', submit: 'form submitted', invalid: 'field invalid', beforeinput: 'text edited', slotchange: 'slot changed' })) addEventListener(type, () => R(name), true)
function survey() {
  const count = (name, f) => { try { if (f()) R(name) } catch {} }
  count('popover open', () => document.querySelector(':popover-open')); count('dialog modal', () => document.querySelector(':modal')); count('custom element defined', () => customElements.get('x-box') && document.querySelector('x-box:defined'))
  count('iframe with content', () => [...document.querySelectorAll('iframe')].some(f => f.contentDocument?.body?.childNodes.length)); count('animations running', () => document.getAnimations().length)
  count('font in document.fonts', () => [...document.fonts].some(f => f.status === 'loaded')); count('contenteditable', () => document.querySelector('[contenteditable]')?.isContentEditable); count('canvas', () => document.querySelector('canvas')); count('pages', () => true)
  return reached
}
