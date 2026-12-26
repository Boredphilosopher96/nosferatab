// Makes a random page from a seed. Each line stands alone, so that shrinking can drop any of them.
import { readFileSync } from 'node:fs'

const PRELUDE = readFileSync(new URL('prelude.js', import.meta.url), 'utf8').replace(/^\s*\/\/.*\n/gm, '')
const DECLARATIONS = readFileSync(new URL('../css-golden.txt', import.meta.url), 'utf8').split('\n').filter(l => l && !l.startsWith('#') && l.includes('|')).map(l => l.replace('|', ':'))

export function dice(seed) {
  let s = seed >>> 0
  const random = () => {
    s = (s + 0x6d2b79f5) >>> 0
    let t = Math.imul(s ^ (s >>> 15), 1 | s)
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296
  }
  const roll = n => Math.floor(random() * n)
  return { roll, pick: list => list[roll(list.length)] }
}

const words = s => s.split(' ')
const TAGS = words('div div div span span p a b ul li table tbody tr td th caption colgroup col form input input button select option optgroup textarea label fieldset legend details summary dialog template slot iframe img canvas svg g path rect circle text use defs linearGradient clipPath mask foreignObject h1 pre br hr style script video object progress meter ruby rt my-el x-box math mi mrow article section picture source output datalist')
const EVENTS = words('click mousedown mouseup mousemove mouseover mouseout mouseenter mouseleave pointerdown pointermove keydown keyup input beforeinput change focus blur focusin focusout scroll scrollend resize load error toggle beforetoggle cancel close submit reset invalid select selectionchange slotchange animationstart animationiteration animationend animationcancel transitionrun transitionstart transitionend transitioncancel DOMContentLoaded hashchange popstate storage message wheel copy cut paste x y')
const ATTRIBUTES = words('id class style hidden inert open popover tabindex type value name src href dir lang colspan rowspan span rows cols size multiple checked disabled selected contenteditable slot width height viewBox d x y r fill transform points for form maxlength min max step pattern required readonly draggable srcdoc is part exportparts data-a aria-label role onclick onload start reversed preserveAspectRatio clip-path mask filter gradientUnits offset stroke-dasharray font-size')
const NUMBERS = words('0 1 -1 2 3 7 10 100 .5 -0 65535 65536 1e5 16777216 2147483647 -2147483648 4294967295 4294967296 1e9 -1e9 1e15 9007199254740991 1e30 -1e30 1e308 5e-324 NaN Infinity -Infinity')
const LENGTHS = words('0 1px 10px 50% 100% 200% -5px 1e9px -1e9px 1e30px 33554431px 5em 10vw 3rem 1e-9px auto calc(50%-1px) min-content max-content fit-content')
const TYPES = words('text checkbox radio number range date time color file hidden password submit reset button image email month week datetime-local search x')
const STYLES = ['display:none', 'display:block', 'display:inline', 'display:inline-block', 'display:flex', 'display:inline-flex', 'display:grid', 'display:contents', 'display:table', 'display:table-row', 'display:table-cell', 'display:list-item', 'display:flow-root', 'display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical',
  'position:absolute', 'position:fixed', 'position:sticky;top:0', 'position:relative', 'float:left', 'float:right', 'clear:both', 'overflow:auto', 'overflow:hidden', 'overflow:scroll', 'overflow:clip', 'columns:3', 'column-count:1000', 'writing-mode:vertical-rl', 'direction:rtl', 'transform:rotate(9deg) scale(1e9)', 'transform:perspective(1px) rotateX(89deg)', 'filter:blur(9px)', 'filter:drop-shadow(1px 1px 9px red)', 'backdrop-filter:blur(3px)', 'opacity:.5', 'mix-blend-mode:multiply', 'clip-path:circle(40%)', 'mask-image:linear-gradient(red,transparent)', 'will-change:transform',
  'container-type:size', 'container-type:inline-size', 'contain:strict', 'content-visibility:auto', 'content-visibility:hidden', 'white-space:pre-wrap', 'font-size:0', 'font-size:1e5px', 'line-height:0', 'zoom:.1', 'zoom:20', 'transition:all .05s', 'transition:width 1s -0.5s,color .01s', 'animation:k .05s infinite alternate', 'animation:k 1s steps(3) both', 'animation:q .01s 3', 'counter-increment:c 2147483647', 'content:counter(c) "x"', 'background:url(#a) 1px 1px/1px 1px,linear-gradient(red,blue)', 'box-shadow:0 0 1e4px 1e4px red', 'border:1e5px dashed blue', 'border-image:linear-gradient(red,blue) 30 round', 'border-radius:50%/1e9px', 'scroll-snap-type:both mandatory', 'scroll-behavior:smooth', 'overscroll-behavior:none', 'resize:both;overflow:hidden', 'position-area:top', 'grid-template:repeat(3,1fr)/repeat(auto-fill,minmax(1px,1fr))', 'grid-area:2/3/9/-1', 'inset:0', 'text-overflow:ellipsis;overflow:hidden;white-space:nowrap', '--a:var(--b)', '--b:var(--a)', 'width:var(--a,10px)', 'user-select:none', 'pointer-events:none', 'visibility:hidden', 'initial-letter:3', 'text-decoration:underline wavy red 1e4px', 'border-collapse:collapse', 'aspect-ratio:1/1e9', 'object-fit:cover', 'hyphens:auto', 'text-wrap:balance']
const TEXT = ['x', 'word word word', ' ', '\u05d0\u05d1 abc \u05d2', '\u{1f600}', 'e\u0301\u0302', 'super\u00adcali\u200bfragilistic', '\u202e\u2066x', '1 2 3', '\u4e2d\u6587\u5b57', '\ud83d']

/// `api` maps each interface to its members as `{ name, how }`, see [[members]] in fuzz.mjs.
export function makePage(seed, api) {
  const { roll, pick } = dice(seed)
  const interfaces = Object.keys(api)
  const n = () => roll(40)
  const text = () => roll(30) ? pick(TEXT) : pick(TEXT).repeat(2000)
  const style = () => Array.from({ length: 1 + roll(4) }, () => {
    const which = roll(5)
    if (which < 2) return pick(STYLES)
    if (which < 4) return pick(DECLARATIONS)
    return `${pick(words('width height min-width max-height margin padding top left right bottom gap flex-basis font-size line-height text-indent letter-spacing border-width inset outline-offset perspective translate column-gap row-gap scroll-margin'))}:${pick(LENGTHS)}`
  }).join(';').replaceAll('"', "'")
  const simple = () => pick([pick(TAGS), pick(TAGS), '.a', '.b', '#i' + roll(5), '*', '[data-a]', ':host', '::slotted(*)', ':hover', ':focus', ':checked', ':nth-child(2n+1)', ':nth-last-child(1e9n - 3)', ':not(.a)', ':has(> .b)', ':is(div,span)', ':empty', ':first-child', '::part(p)', ':popover-open', ':modal', ':open'])
  const selector = () => Array.from({ length: 1 + roll(3) }, simple).join(pick([' ', '>', '+', '~', ',', ''])) + pick(['', '', '', '::before', '::after', '::marker', '::first-line', '::first-letter', '::selection', '::placeholder', '::backdrop'])
  const rule = (depth = 0) => {
    const which = depth > 2 ? 0 : roll(22)
    const inner = () => rule(depth + 1)
    if (which < 12) return `${selector()}{${style()}}`
    return [`@media (min-width:${roll(1500)}px){${which === 12 && inner()}}`, `@container (width > ${roll(500)}px){${which === 13 && inner()}}`, `@supports (display:grid){${which === 14 && inner()}}`, `@layer l${roll(3)}{${which === 15 && inner()}}`,
      `@keyframes ${pick(['k', 'q'])}{0%{${style()}}37%{${style()}}to{${style()}}}`, `@scope (.a) to (.b){${which === 17 && inner()}}`, `${selector()}{${style()};&:hover{${style()}} ${which === 18 && inner()}}`,
      `@property --a{syntax:"<length>";inherits:${roll(2) === 1};initial-value:3px}`, `@font-face{font-family:f${roll(3)};src:url(data:font/woff2,x)}`, `@counter-style s{system:cyclic;symbols:"x" "y"}`][which - 12]
  }
  const attribute = () => {
    const name = pick(ATTRIBUTES)
    const value = name === 'style' ? style() : name === 'type' ? pick(TYPES) : name === 'class' ? pick(['a', 'b', 'a b']) : name === 'id' ? 'i' + roll(5) : name === 'slot' || name === 'name' ? pick(['', 's', 't'])
      : name === 'd' ? 'M0 0L10 1e9 A 1 2 3 0 1 5 5 C1 2 3 4 5 6zm1e30 1' : name === 'transform' ? pick(['scale(0)', 'rotate(1e9)', 'matrix(1 0 0 1e30 0 0)']) : name === 'points' ? '0,0 5,1e9 -7,3' : name === 'viewBox' ? pick(['0 0 10 10', '0 0 0 0', '-1e30 0 1e30 1e-30'])
      : name === 'href' || name === 'src' ? pick(['#i' + roll(5), 'about:blank', 'data:text/html,<p>x', 'gone.png', 'data:image/svg+xml,<svg xmlns=%22http://www.w3.org/2000/svg%22/>', 'javascript:1'])
      : name === 'for' || name === 'form' ? 'i' + roll(5) : name === 'is' ? 'x-box' : name === 'fill' || name === 'clip-path' || name === 'mask' || name === 'filter' ? `url(#i${roll(5)})` : /^on/.test(name) ? `S(()=>$(${n()}).remove())` : pick([pick(NUMBERS), pick(LENGTHS), '', 'x', 'true', 'auto', 'manual'])
    return `${name}="${value}"`
  }
  const open = tag => `<${tag}${Array.from({ length: roll(4) }, () => ' ' + attribute()).join('')}>`
  const markup = (depth = 0) => {
    const tag = pick(TAGS)
    if (tag === 'script') return `<script>S(()=>${depth > 2 ? 0 : expression(2)})</script>`
    if (tag === 'style') return `<style>${rule()}</style>`
    const inner = depth > 3 ? text() : Array.from({ length: roll(4) }, () => roll(2) ? markup(depth + 1) : text()).join('')
    const shadow = roll(15) ? '' : `<template shadowrootmode=${pick(['open', 'closed'])}><slot></slot><slot name=s>${inner}</slot></template>`
    return `${open(tag)}${shadow}${inner}${roll(8) ? `</${tag}>` : ''}`
  }
  const quoted = s => JSON.stringify(s).replaceAll('</script', '<\\/script').replaceAll('<!--', '<\\!--')

  const node = () => pick([`$(${n()})`, `$(${n()})`, `N(${n()})`, `N(${n()})`, `T('${pick(TAGS)}',${n()})`, `O('ShadowRoot',${n()})`, `O('DocumentFragment',${n()})`, `document`, `document.body`, `document.documentElement`, `O('Text',${n()})`, `$(${n()}).cloneNode(true)`, `T('template',${n()}).content`, `(new Document())`, `document.activeElement`, `document.head`])
  const string = depth => pick([() => quoted(text()), () => quoted(pick(TAGS)), () => quoted(pick(ATTRIBUTES)), () => quoted(pick(EVENTS)), () => quoted(markup(2)), () => quoted(selector()), () => quoted(style()), () => quoted(rule()), () => quoted(pick(LENGTHS)), () => quoted(pick(DECLARATIONS).split(':')[0]), () => quoted(pick(DECLARATIONS).replace(/^[^:]*:/, '')), () => `'i${roll(5)}'`, () => `'x'.repeat(${pick([100, 5000, 70000])})`])()
  const callback = depth => pick([`e=>{keep(e);${body(depth)}}`, `function f(e){keep(e);${body(depth)};this.removeEventListener?.(e.type,f)}`, `{handleEvent(e){keep(e);${body(depth)}},acceptNode(x){${body(depth)};return ${1 + roll(3)}}}`, `()=>{${body(depth)};throw 1}`])
  const body = depth => Array.from({ length: 1 + roll(3) }, () => `S(()=>${expression(depth + 1)})`).join(';')
  const value = depth => {
    const which = roll(depth > 2 ? 10 : 14)
    if (which < 3) return pick(NUMBERS)
    if (which < 6) return string(depth)
    if (which < 8) return node()
    if (which === 8) return pick(['null', 'undefined', 'true', 'false', '{}', '[]', '[1,2]', '10n', 'Symbol()', 'window', 'new Uint8Array(9)', '()=>1', `hostile(${roll(1e5)})`])
    if (which === 9) return `O('${pick(interfaces)}',${n()})`
    if (which === 10) return callback(depth)
    if (which === 11) return `{valueOf(){${body(depth)};return ${pick(NUMBERS)}},toString(){${body(depth)};return ${string(depth)}}}`
    if (which === 12) return `{get ${pick(words('bubbles capture once passive signal top left behavior block root threshold rootMargin childList subtree attributes detail relatedTarget mode delegatesFocus startContainer x y width'))}(){${body(depth)};return ${pick([...NUMBERS, 'true', '"smooth"', '[0,.5,1]', 'null'])}},childList:true,subtree:true,mode:'open',bubbles:true}`
    return `{childList:true,subtree:true,attributes:true,characterData:true,attributeOldValue:true,mode:'open',slotAssignment:'manual',bubbles:true,composed:true,cancelable:true,top:${pick(NUMBERS)},left:${pick(NUMBERS)},once:${roll(2) === 1},capture:${roll(2) === 1},threshold:[0,.5,1],preventScroll:true}`
  }
  const member = depth => {
    const face = pick(interfaces)
    const { name, how } = pick(api[face])
    const to = `O('${face}',${n()})`
    const self = face === 'Node' || face === 'EventTarget' ? node() : /^HTML.+Element$/.test(face) || face === 'Element' ? pick([to, node()]) : to
    if (how === 'call') return `${self}.${name}(${Array.from({ length: roll(5) }, () => value(depth)).join(',')})`
    return how === 'set' && roll(3) ? `${self}.${name}=${value(depth)}` : `${self}.${name}`
  }
  const expression = depth => {
    if (depth < 4 && roll(5) === 0) return member(depth)
    const a = node(), b = node(), number = () => pick(NUMBERS), small = () => roll(4)
    return pick([
      () => `${a}.append(${b})`, () => `${a}.insertBefore(${b},${a}.firstChild)`, () => `${a}.remove()`, () => `${a}.replaceWith(${b},'t')`, () => `${a}.innerHTML=${quoted(markup(1))}`, () => `${a}.outerHTML=${quoted(markup(2))}`,
      () => `${a}.textContent=${string(depth)}`, () => `${a}.replaceChildren(...${b}.childNodes)`, () => `${a}.normalize()`, () => `document.adoptNode(${a})`, () => `document.importNode(${a},true)`, () => `${a}.insertAdjacentHTML('${pick(words('beforebegin afterbegin beforeend afterend'))}',${quoted(markup(2))})`,
      () => `${a}.setAttribute(${quoted(attribute().split('=')[0])},${string(depth)})`, () => { const t = attribute(), i = t.indexOf('='); return `${a}.setAttribute('${t.slice(0, i)}',${quoted(t.slice(i + 2, -1))})` }, () => `${a}.removeAttribute('${pick(ATTRIBUTES)}')`,
      () => `${a}.style.cssText=${quoted(style())}`, () => `${a}.className='${pick(['a', 'b', ''])}'`, () => `${a}.style.setProperty(${quoted(pick(DECLARATIONS).split(':')[0])},${string(depth)})`,
      () => `${a}.addEventListener('${pick(EVENTS)}',${depth > 2 ? '()=>1' : callback(depth)},${pick(['true', 'false', '{once:true}', '{capture:true,once:true}', '{passive:true}'])})`, () => `${a}.dispatchEvent(new ${pick(['Event', 'MouseEvent', 'CustomEvent'])}('${pick(EVENTS)}',{bubbles:true,composed:true,cancelable:true}))`, () => `${a}.dispatchEvent(O('Event',${n()}))`, () => `${a}.on${pick(EVENTS)}=${depth > 2 ? 'null' : callback(depth)}`,
      () => `${a}.click()`, () => `${a}.focus()`, () => `${a}.blur()`, () => `${a}.getBoundingClientRect().height`, () => `${a}.offsetWidth`, () => `getComputedStyle(${a}).${pick(words('width height color transform display marginTop lineHeight content gridTemplateColumns'))}`, () => `getComputedStyle(${a},'${pick(['::before', '::after', '::marker', ''])}').width`,
      () => `${a}.scrollTo(${number()},${number()})`, () => `${a}.scrollTop=${number()}`, () => `${a}.scrollIntoView({behavior:'${pick(['smooth', 'instant'])}',block:'${pick(['center', 'nearest', 'end'])}'})`, () => `scrollBy(${number()},${number()})`, () => `document.elementsFromPoint(${roll(800)},${roll(600)}).length`,
      () => `${a}.attachShadow({mode:'open'}).innerHTML=${quoted(pick(['<slot></slot>', '<slot name=s><b>x</b></slot><slot></slot>', '<style>:host{display:block}::slotted(*){color:red}</style><slot></slot>', markup(2)]))}`, () => `${a}.slot='s'`, () => `T('slot',${n()}).assignedNodes({flatten:true}).length`,
      () => `document.styleSheets[${small()}].insertRule(${quoted(rule())},${small()})`, () => `document.styleSheets[${small()}].deleteRule(${small()})`, () => `document.styleSheets[${small()}].cssRules[${small()}].style.cssText=${quoted(style())}`, () => `document.styleSheets[${small()}].cssRules[${small()}].selectorText=${quoted(selector())}`, () => `document.styleSheets[${small()}].disabled=${roll(2) === 1}`, () => `document.styleSheets[${small()}].media.mediaText='${pick(['print', 'all', '(width>300px)'])}'`,
      () => `{const s=keep(new CSSStyleSheet());s.replaceSync(${quoted(rule())});O('ShadowRoot',${n()}).adoptedStyleSheets=[s,s];document.adoptedStyleSheets.push(s)}`.replace(/^\{(.*)\}$/, '(()=>{$1})()'),
      () => `O('Range',${n()}).set${pick(['Start', 'End'])}(${a},${small()})`, () => `O('Range',${n()}).${pick(['deleteContents()', 'extractContents()', 'cloneContents()', 'getClientRects()', 'getBoundingClientRect()', 'toString()', 'cloneRange()', `insertNode(${b})`, `surroundContents(${b})`, `selectNode(${b})`, `selectNodeContents(${b})`])}`,
      () => `getSelection().${pick([`collapse(${a},${small()})`, `extend(${a},${small()})`, `selectAllChildren(${a})`, `setBaseAndExtent(${a},0,${b},${small()})`, 'deleteFromDocument()', `modify('${pick(['move', 'extend'])}','${pick(['forward', 'backward', 'left'])}','${pick(['character', 'word', 'line', 'lineboundary', 'paragraph', 'documentboundary'])}')`, `addRange(O('Range',${n()}))`, 'toString()'])}`,
      () => `document.execCommand('${pick(words('insertText delete forwardDelete selectAll bold insertParagraph copy cut paste undo'))}',false,${string(depth)})`,
      () => `document.create${pick(['TreeWalker', 'NodeIterator'])}(${a},${pick(['-1', '1', '4', '5'])}${depth > 2 ? '' : ',' + callback(depth)})`, () => `O('TreeWalker',${n()}).${pick(words('nextNode() previousNode() parentNode() firstChild() lastChild() nextSibling() previousSibling()'))}`, () => `O('NodeIterator',${n()}).${pick(['nextNode()', 'previousNode()', 'nextNode()'])}`, () => `O('TreeWalker',${n()}).currentNode=${a}`,
      () => `O('MutationObserver',${n()}).observe(${a},{childList:true,subtree:true,attributes:true,characterData:true,characterDataOldValue:true})`, () => depth > 2 ? 'O("MutationObserver",1).takeRecords()' : `new MutationObserver(${callback(depth)}).observe(${a},{childList:true,subtree:true,attributes:true})`,
      () => depth > 2 ? `O('ResizeObserver',1).disconnect()` : `new ResizeObserver(${callback(depth)}).observe(${a})`, () => depth > 2 ? `O('IntersectionObserver',1).takeRecords()` : `new IntersectionObserver(${callback(depth)},{threshold:[0,.5,1],rootMargin:'${pick(['10px', '-50%', '1e9px'])}'}).observe(${a})`,
      () => depth > 2 ? '1' : `requestAnimationFrame(${callback(depth)})`, () => depth > 2 ? '1' : `setTimeout(${callback(depth)},${roll(30)})`, () => depth > 2 ? '1' : `queueMicrotask(${callback(depth)})`, () => depth > 2 ? '1' : `customElements.define('${pick(['x-box', 'my-el'])}',class extends HTMLElement{static observedAttributes=['class','style'];constructor(){super();${body(depth)}}connectedCallback(){${body(depth)}}disconnectedCallback(){${body(depth)}}adoptedCallback(){${body(depth)}}attributeChangedCallback(){${body(depth)}}})`,
      () => `T('dialog',${n()}).${pick(['showModal()', 'show()', 'close()', 'open=true', 'open=false'])}`, () => `${a}.${pick(['showPopover()', 'hidePopover()', 'togglePopover()'])}`, () => `T('details',${n()}).open=${roll(2) === 1}`,
      () => `T('iframe',${n()}).srcdoc=${quoted(markup(2))}`, () => `T('iframe',${n()}).contentDocument.body.append(${a})`, () => `T('input',${n()}).type='${pick(TYPES)}'`, () => `T('input',${n()}).value=${string(depth)}`, () => `T('${pick(['input', 'textarea'])}',${n()}).setSelectionRange(${number()},${number()})`, () => `T('${pick(['input', 'textarea'])}',${n()}).setRangeText('é',${small()},${number()})`, () => `T('select',${n()}).selectedIndex=${number()}`, () => `T('select',${n()}).options.length=${pick([0, 1, 50])}`, () => `T('form',${n()}).${pick(['reset()', 'requestSubmit()', 'checkValidity()', 'elements.length'])}`,
      () => `T('canvas',${n()}).${pick(['width', 'height'])}=${pick([0, 1, 300, 5000, 40000, 1e9])}`, () => { const c = `O('CanvasRenderingContext2D',${n()})`; return `${c}.${pick(api.CanvasRenderingContext2D?.filter(m => m.how === 'call') ?? [{ name: 'save' }]).name}(${Array.from({ length: roll(7) }, () => roll(6) ? number() : value(depth)).join(',')})` },
      () => `O('CanvasRenderingContext2D',${n()}).drawImage(T('${pick(['canvas', 'img', 'svg', 'video'])}',${n()}),${number()},${number()},${number()},${number()})`,
      () => `history.${pick(["pushState({a:1},'','#x')", 'back()', 'forward()', 'go(-1)', "replaceState(null,'','?q')"])}`, () => `location.hash=${quoted(pick(['i1', 'i2', '', 'x y']))}`, () => `localStorage.setItem(${string(depth)},${string(depth)})`, () => `sessionStorage.${pick(['clear()', 'key(1e9)', 'length', "removeItem('x')"])}`,
      () => `document.write(${quoted(markup(2))})`, () => `document.${pick(['open()', 'close()', 'createElement("div")', 'createElementNS("http://www.w3.org/2000/svg","g")', 'title="x"'])}`, () => `postMessage(${value(depth)},'*')`, () => `X(${roll(1e9)})`, () => `X(${roll(1e9)})`, () => `(()=>{left-=500;let e=${a};for(let i=0;i<${pick([50, 300, 1200])};i++){const c=document.createElement('${pick(TAGS)}');e.append(c);e=c}})()`,
    ])()
  }

  const css = Array.from({ length: roll(12) }, rule).map(r => r + '\n').join('')
  const html = Array.from({ length: 3 + roll(20) }, () => markup() + '\n').join('')
  const js = Array.from({ length: 5 + roll(50) }, () => `S(()=>${expression(0)});\n`).join('')
  return `${roll(5) ? '<!DOCTYPE html>' : ''}<!-- seed ${seed} --><meta charset=utf-8>\n<style>\n${css}</style>\n<script>\n${PRELUDE}</script>\n${html}<script>\n${js}</script>\n`
}
