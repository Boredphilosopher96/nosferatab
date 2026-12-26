// Runs inside the page: builds a document from a description, changes it, and says how all of it looks.
// `E` holds every element by the number it got when it was made, so that steps mean the same in each page.
const E = [], onTop = []
const put = (parent, before, d) => {
  if (d.text !== undefined) { const t = document.createTextNode(d.text); parent.insertBefore(t, before); return t }
  const e = d.svg ? document.createElementNS('http://www.w3.org/2000/svg', d.tag) : document.createElement(d.tag)
  E[d.id] = e
  for (const [k, v] of d.attrs) e.setAttribute(k, v)
  if (d.shadow) { const s = e.attachShadow({ mode: 'open' }); for (const c of d.shadow) put(s, null, c) }
  for (const c of d.kids) put(e, null, c)
  parent.insertBefore(e, before)
  return e
}
const place = (k, i) => { const p = E[k]; return p.childNodes.length ? p.childNodes[i % (p.childNodes.length + 1)] ?? null : null }
const sheetOf = i => { const all = document.querySelectorAll('style'); return all.length ? all[i % all.length].sheet : null }
const does = {
  attr: (k, name, value) => value === null ? E[k].removeAttribute(name) : E[k].setAttribute(name, value),
  toggle: (k, c) => E[k].classList.toggle(c),
  prop: (k, name, value) => E[k].style.setProperty(name, value),
  text: (k, i, s) => { const t = [...E[k].childNodes].filter(c => c.nodeType === 3); if (t.length) t[i % t.length].data = s; else E[k].append(s) },
  splice: (k, i, s) => { const t = [...E[k].childNodes].filter(c => c.nodeType === 3); if (t.length) t[i % t.length].splitText(Math.min(s, t[i % t.length].length)) },
  normalize: k => E[k].normalize(),
  remove: k => { if (E[k] !== document.body) E[k].remove() },
  move: (k, to, i) => { if (E[k] !== document.body && !E[k].contains(E[to]) && !E[k].shadowRoot?.contains(E[to])) E[to].insertBefore(E[k], place(to, i)) },
  insert: (to, i, d) => put(E[to], place(to, i), d),
  html: (k, s) => { E[k].innerHTML = s },
  empty: k => E[k].replaceChildren(),
  slot: (k, name) => { E[k].slot = name },
  shadow: (k, d) => { if (!E[k].shadowRoot) { const s = E[k].attachShadow({ mode: 'open' }); for (const c of d) put(s, null, c) } },
  addRule: (i, at, rule) => { const s = sheetOf(i); s.insertRule(rule, at % (s.cssRules.length + 1)) },
  dropRule: (i, at) => { const s = sheetOf(i); if (s.cssRules.length) s.deleteRule(at % s.cssRules.length) },
  setRule: (i, at, name, value) => { const s = sheetOf(i); s.cssRules[at % s.cssRules.length].style.setProperty(name, value) },
  select: (i, at, selector) => { const s = sheetOf(i); s.cssRules[at % s.cssRules.length].selectorText = selector },
  sheet: (i, text) => { const a = document.querySelectorAll('style'); a[i % a.length].textContent = text },
  newSheet: text => { const s = document.createElement('style'); s.textContent = text; document.head.append(s) },
  dropSheet: i => { const a = document.querySelectorAll('head style'); if (a.length > 1) a[i % a.length].remove() },
  disable: (i, on) => { sheetOf(i).disabled = on },
  media: (i, text) => { sheetOf(i).media.mediaText = text },
  check: (k, on) => { E[k].checked = on },
  value: (k, s) => { E[k].value = s },
  focus: k => E[k].focus({ preventScroll: true }),
  blur: () => document.activeElement?.blur(),
  popover: (k, on) => { E[k].popover = 'manual'; if (on) { E[k].showPopover(); onTop.push(E[k]) } else E[k].hidePopover() },
  modal: (k, on) => { if (on) { E[k].showModal(); onTop.push(E[k]) } else E[k].close() },
  scroll: (k, x, y) => E[k].scrollTo(x, y),
  // What brings style, layout or only a part of it up to date between two changes.
  look: (k, what) => what === 0 ? document.body.offsetHeight : what === 1 ? getComputedStyle(E[k]).color : what === 2 ? E[k].getBoundingClientRect() : what === 4 ? void look() : document.elementFromPoint(20, 20),
}
const onSheets = /rule|sheet|select|disable|media/i
function step([what, ...args]) {
  // A style element's own text and attributes change through the steps for sheets only.
  const about = onSheets.test(what) ? [] : what === 'move' ? args.slice(0, 2) : [args[0]]
  if (about.some(k => E[k]?.localName === 'style')) return
  try { does[what](...args) } catch (e) { if (e instanceof TypeError || e instanceof ReferenceError) return String(e) }
}

/// Everything that decides how the document looks, as data that [[build]] takes.
function state() {
  const id = new Map(), marks = []
  E.forEach((e, i) => id.set(e, i))
  // Above every number that a later step gives out.
  let next = Math.max(E.length, 1000)
  const read = n => {
    if (n.nodeType === 3) return { text: n.data }
    if (n.nodeType !== 1) return null
    if (!id.has(n)) { id.set(n, next); E[next++] = n }
    const d = { tag: n.localName, svg: n.namespaceURI.endsWith('svg'), id: id.get(n), attrs: [...n.attributes].map(a => [a.name, a.value]), kids: [] }
    if (n.localName === 'style') {
      const s = n.sheet
      if (s) { d.kids = [{ text: [...s.cssRules].map(r => r.cssText).join('\n') }]; if (s.disabled) marks.push(['off', d.id]); if (s.media.mediaText) d.attrs = [...d.attrs.filter(a => a[0] !== 'media'), ['media', s.media.mediaText]]; else d.attrs = d.attrs.filter(a => a[0] !== 'media') }
      return d
    }
    if (/^(input|textarea)$/.test(n.localName)) marks.push(['field', d.id, n.value, n.checked, n.type])
    if (n.scrollTop || n.scrollLeft) marks.push(['scroll', d.id, n.scrollLeft, n.scrollTop])
    if (n.shadowRoot) d.shadow = [...n.shadowRoot.childNodes].map(read).filter(Boolean)
    d.kids = [...n.childNodes].map(read).filter(Boolean)
    return d
  }
  const head = [...document.head.childNodes].filter(n => n.localName === 'style').map(read), body = read(document.body)
  const top = []
  for (const e of onTop.toReversed()) if (!top.some(t => t[1] === id.get(e)) && e.isConnected) { if (e.matches(':modal')) top.unshift(['modal', id.get(e)]); else if (e.matches(':popover-open')) top.unshift(['popover', id.get(e)]) }
  let active = document.activeElement
  while (active?.shadowRoot?.activeElement) active = active.shadowRoot.activeElement
  return { root: [...document.documentElement.attributes].map(a => [a.name, a.value]), head, body, marks, top, active: active && active !== document.body ? id.get(active) ?? null : null }
}

function build(d) {
  for (const [k, v] of d.root ?? []) document.documentElement.setAttribute(k, v)
  for (const s of d.head) put(document.head, null, s)
  for (const [k, v] of d.body.attrs) document.body.setAttribute(k, v)
  E[d.body.id] = document.body
  if (d.body.shadow) { const s = document.body.attachShadow({ mode: 'open' }); for (const c of d.body.shadow) put(s, null, c) }
  for (const c of d.body.kids) put(document.body, null, c)
  for (const m of d.marks ?? []) {
    if (m[0] === 'off') E[m[1]].sheet.disabled = true
    if (m[0] === 'field') { try { if (E[m[1]].value !== m[2]) E[m[1]].value = m[2] } catch {} if (m[3] !== undefined && E[m[1]].checked !== m[3]) E[m[1]].checked = m[3] }
  }
  for (const [how, k] of d.top ?? []) { const open = E[k].hasAttribute('open'); if (how === 'modal') { E[k].removeAttribute('open'); E[k].showModal() } else E[k].showPopover(); onTop.push(E[k]) }
  if (d.active != null) E[d.active].focus({ preventScroll: true }); else if (d.top?.length) document.activeElement?.blur()
  for (const m of d.marks ?? []) if (m[0] === 'scroll') E[m[1]].scrollTo(m[2], m[3])
}

const r = b => [b.x, b.y, b.width, b.height].map(v => +v.toFixed(4)).join(' ')
/// One line for each fact, so that the first difference names itself. `styles` asks for all computed values.
function look() {
  const out = {}, walk = (n, where) => {
    if (n.localName === 'style') return
    let i = 0
    for (const c of n.childNodes) {
      const at = `${where}/${i++}`
      if (c.nodeType === 3) { const g = document.createRange(); g.selectNodeContents(c); out[`${at} text rects`] = [...g.getClientRects()].map(r).join(', '); continue }
      if (c.nodeType !== 1) continue
      const me = `${at}${c.localName}`
      out[`${me} rects`] = [...c.getClientRects()].map(r).join(', ')
      out[`${me} sizes`] = [c.offsetLeft, c.offsetTop, c.offsetWidth, c.offsetHeight, c.clientLeft, c.clientTop, c.clientWidth, c.clientHeight, c.scrollWidth, c.scrollHeight, c.scrollLeft, c.scrollTop].join(' ')
      for (const pseudo of [null, '::before', '::after', '::marker', '::first-letter', '::first-line']) {
        const s = getComputedStyle(c, pseudo)
        // Most have none of these, and then all values are those of an element without rules.
        if (pseudo === '::before' || pseudo === '::after' ? s.content === 'none' : pseudo === '::marker' ? s.display !== 'list-item' && getComputedStyle(c).display !== 'list-item' : pseudo && !/^(p|div|h1|section)$/.test(c.localName)) continue
        for (let k = 0; k < s.length; k++) out[`${me}${pseudo ?? ''} ${s[k]}`] = s.getPropertyValue(s[k])
        for (const v of ['--a', '--b', '--n']) out[`${me}${pseudo ?? ''} ${v}`] = s.getPropertyValue(v)
      }
      if (c.shadowRoot) walk(c.shadowRoot, `${me}#`)
      walk(c, me)
    }
  }
  walk(document, '')
  for (let x = 5; x < 300; x += 37) for (let y = 5; y < 220; y += 31) { const all = document.elementsFromPoint(x, y); out[`hit ${x},${y}`] = all.map(e => E.indexOf(e)).join(' ') }
  return out
}

/// A plain matcher over the description of a selector, to hold the browser's own against.
const kin = { ' ': e => { const a = []; while ((e = e.parentNode) && e.nodeType === 1) a.push(e); return a }, '>': e => e.parentNode?.nodeType === 1 ? [e.parentNode] : [], '+': e => e.previousElementSibling ? [e.previousElementSibling] : [], '~': e => { const a = []; while (e = e.previousElementSibling) a.push(e); return a } }
const inOrder = (a, b, n) => { const d = n - b; return a === 0 ? d === 0 : d / a >= 0 && Number.isInteger(d / a) }
const siblings = e => e.parentNode ? [...e.parentNode.children] : [e]
const simple = {
  tag: (e, v) => v === '*' || e.localName === v, id: (e, v) => e.id === v, class: (e, v) => e.getAttribute('class') !== null && e.getAttribute('class').split(/[ \t\n\f\r]+/).includes(v),
  attr: (e, name, op, v) => { const a = e.getAttribute(name); if (a === null) return false; switch (op) { case '': return true; case '=': return a === v; case '~=': return v !== '' && a.split(/\s+/).includes(v); case '^=': return v !== '' && a.startsWith(v); case '$=': return v !== '' && a.endsWith(v); case '*=': return v !== '' && a.includes(v); case '|=': return a === v || a.startsWith(v + '-') } },
  not: (e, l, scope) => !matchesAny(e, l, scope), is: (e, l, scope) => matchesAny(e, l, scope), where: (e, l, scope) => matchesAny(e, l, scope),
  has: (e, l) => l.some(([comb, c]) => (comb === ' ' ? [...e.querySelectorAll('*')] : comb === '>' ? [...e.children] : comb === '+' ? [e.nextElementSibling].filter(Boolean) : siblings(e).slice(siblings(e).indexOf(e) + 1)).some(x => compound(x, c, e))),
  nth: (e, a, b, of, scope) => { if (of && !matchesAny(e, of, scope)) return false; const s = siblings(e).filter(x => !of || matchesAny(x, of, scope)); return inOrder(a, b, s.indexOf(e) + 1) },
  nthLast: (e, a, b, of, scope) => { if (of && !matchesAny(e, of, scope)) return false; const s = siblings(e).filter(x => !of || matchesAny(x, of, scope)).reverse(); return inOrder(a, b, s.indexOf(e) + 1) },
  nthType: (e, a, b) => inOrder(a, b, siblings(e).filter(x => x.localName === e.localName && x.namespaceURI === e.namespaceURI).indexOf(e) + 1),
  only: e => siblings(e).length === 1, empty: e => ![...e.childNodes].some(c => c.nodeType === 1 || c.nodeType === 3 && c.length), root: e => e === document.documentElement,
  scope: (e, _, scope) => scope ? e === scope : e === document.documentElement, checked: e => e.localName === 'input' && /^(checkbox|radio)$/.test(e.type) && e.checked || e.localName === 'option' && e.selected,
  disabled: e => /^(input|button|textarea|select|fieldset|option)$/.test(e.localName) && e.namespaceURI.endsWith('xhtml') && (e.hasAttribute('disabled') || !!e.localName.match(/^(input|button|textarea|select|fieldset)$/) && inDisabled(e)),
}
const inDisabled = e => { for (let p = e.parentElement, child = e; p; child = p, p = p.parentElement) if (p.localName === 'fieldset' && p.hasAttribute('disabled') && !(child.localName === 'legend' && [...p.children].find(c => c.localName === 'legend') === child)) return true; return false }
const compound = (e, c, scope) => c.every(([what, ...a]) => what === 'scope' ? simple.scope(e, null, scope) : /^(not|is|where)$/.test(what) ? simple[what](e, a[0], scope) : /^nth(Last)?$/.test(what) ? simple[what](e, a[0], a[1], a[2], scope) : simple[what](e, ...a))
const complex = (e, s, scope, i = s.length - 1) => compound(e, s[i][1], scope) && (i === 0 || kin[s[i][0]](e).some(x => complex(x, s, scope, i - 1)))
const matchesAny = (e, list, scope) => list.some(s => complex(e, s, scope))

/// Holds querySelectorAll, querySelector, matches and closest against the plain walk. Says the first that differ.
function find(queries) {
  const every = [...document.querySelectorAll('*')], name = l => l.map(e => e === null ? 'null' : `${e.localName}${E.indexOf(e)}`).join(' ')
  const apart = E[0]?.isConnected === false ? [E[0]] : [], fragment = document.createDocumentFragment()
  fragment.append(...[...document.body.childNodes].map(c => c.cloneNode(true)))
  const roots = [document, fragment, ...every.map(e => e.shadowRoot).filter(Boolean), ...E.filter((e, i) => e && i % 3 === 0), ...apart]
  for (const { text, list } of queries) {
    let first
    try { document.querySelector(text) } catch (e) { return `${text}: ${e}` }
    for (const root of roots) {
      const scope = root.nodeType === 1 ? root : null, below = [], down = n => { for (const c of n.children) { below.push(c); down(c) } }
      down(root)
      // Without an element as the root, :scope is the root itself, which no element is, except in a document.
      const want = below.filter(e => matchesAny(e, list, scope ?? (root === document ? null : root))), got = [...root.querySelectorAll(text)]
      if (want.length !== got.length || want.some((e, i) => e !== got[i])) return `${root.nodeName}${E.indexOf(root)}.querySelectorAll(${JSON.stringify(text)}) is [${name(got)}], not [${name(want)}]`
      if (root.querySelector(text) !== (want[0] ?? null)) return `${root.nodeName}${E.indexOf(root)}.querySelector(${JSON.stringify(text)}) is ${name([root.querySelector(text)])}, not ${name([want[0] ?? null])}`
    }
    for (const e of [...every, ...apart]) {
      if (e.matches(text) !== matchesAny(e, list, e)) return `${name([e])}.matches(${JSON.stringify(text)}) is ${e.matches(text)}`
      let want = e
      while (want && !(want.nodeType === 1 && matchesAny(want, list, e))) want = want.parentElement
      if (e.closest(text) !== want) return `${name([e])}.closest(${JSON.stringify(text)}) is ${name([e.closest(text)])}, not ${name([want])}`
    }
  }
  return ''
}
