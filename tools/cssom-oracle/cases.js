// What scripts see of style attributes and style sheets. Every row is evaluated in turn on one page,
// and `d` is an element that starts without styles.
exports.PAGE = `<!doctype html><style id=one>p { color: red; margin: 1px 2px }
@media (min-width: 100px) { .m { width: 10px } }
@font-face { font-family: F; src: url(f.woff) }
@keyframes k { from { top: 0px } 50% { top: 5px } to { top: 9px } }
@supports (display: grid) { .s { width: 5px } }
@layer base { .l { width: 6px } }</style><style id=two media="print">b { color: blue }</style><div id=d></div><p id=p class="m a">x</p>`;

const inline = (text) => `d.style.cssText = ${JSON.stringify(text)}; d.style.cssText`;
exports.STYLE = [
  ...[
    'color: red', 'COLOR: RED;', 'color:red;color:blue', 'color: red !important; width: 1px', 'color: red !important; color: blue',
    'width: 1px; color: red !important; height: 2px', 'margin: 1px', 'margin: 1px 2px 3px 4px', 'margin-top: 1px; margin-right: 1px; margin-bottom: 1px; margin-left: 1px',
    'margin-top: 1px; margin-right: 2px', 'margin: 1px; margin-top: 2px', 'margin: 1px; margin-top: 2px !important', 'margin-top: 2px; margin: 1px',
    'padding: 1px 2px; color: red; padding-left: 3px', 'background: red', 'background: url(a.png) no-repeat', 'background-color: red', 'border: 1px solid red',
    'border: 1px solid red; border-top-width: 2px', 'border-top: 1px solid red', 'border-width: 1px', 'font: 12px/1.5 Arial', 'font: 12px Arial; font-weight: bold',
    'flex: 1', 'flex: 1 1 auto', 'flex-grow: 1', 'grid-area: a', 'grid-template-columns: 1fr 2fr', 'inset: 0', 'top: 0; right: 0; bottom: 0; left: 0',
    'transition: all 1s', 'transition: color 1s ease, width 2s', 'animation: k 1s', 'overflow: hidden', 'overflow-x: hidden; overflow-y: auto', 'overflow-x: hidden',
    '--a: 1', '--a:  x  y ; color: var(--a)', '--a:', 'margin: var(--a)', 'margin: var(--a); margin-top: 1px', 'margin-top: var(--a) !important', 'width: calc(1px + 2px)', 'width: calc(100% - 2px)', 'width: 0', 'width: 010.50px', 'transform: translate(1px,2px)  rotate(3deg)',
    'color: #ABC', 'color: rgb(1 2 3 / 50%)', 'color: hsl(120 100% 50%)', 'color: currentcolor', 'bogus: 1', 'color: bogus', 'color: red; color: bogus', 'width: 1px; bogus', 'color: inherit', 'margin: inherit', 'all: unset', 'all: initial; color: red',
    'font-family: "A B", serif', "content: 'x'", 'display: -webkit-box', '-webkit-transform: none', 'word-wrap: break-word', 'gap: 1px 2px', 'border-radius: 1px / 2px', 'text-decoration: underline', 'list-style: none', 'outline: 1px solid red',
    'margin-inline: 1px 2px', 'margin-left: 1px; margin-inline-start: 2px; margin-left: 3px', 'place-items: center', 'columns: 2', 'opacity: 50%', 'z-index: 1.5', 'line-height: 1.5', 'border: none', 'border: 0', 'border-color: red blue', 'white-space: nowrap', 'aspect-ratio: 16/9', 'filter: blur(2px)', 'box-shadow: 0 0 1px red, inset 1px 1px blue', 'mask: none', 'width: 1px;;; height: 2px', '/* a */ width: 1px /* b */', 'width: 1px; {} height: 2px', 'translate: 1px 0px', 'user-select: none', '-webkit-user-select: none', 'cursor: pointer', 'grid: none', 'scroll-margin: 1px',
  ].map(inline),
  "d.style.cssText = ''; d.style.margin = '1px 2px'; [d.style.length, d.style[0], d.style.item(3), d.style.marginLeft, d.style.margin, d.getAttribute('style')]",
  "d.style.marginLeft = '5px'; [d.style.length, d.style.margin, d.style.cssText]",
  "d.style.marginLeft = ''; [d.style.length, d.style.margin, d.style.cssText]",
  "d.style.removeProperty('margin-top')", "d.style.cssText", "d.style.removeProperty('margin')", "d.style.cssText",
  "d.style.margin = '1px'; d.style.removeProperty('margin')", "d.style.cssText",
  "d.style.setProperty('border', '1px solid red', 'important'); [d.style.cssText, d.style.getPropertyPriority('border'), d.style.getPropertyPriority('border-top-color'), d.style.borderTop]",
  "d.style.setProperty('border-top-width', '2px'); [d.style.cssText, d.style.getPropertyPriority('border'), d.style.border, d.style.borderWidth]",
  "d.style.cssText = 'margin: var(--x)'; [d.style.margin, d.style.marginTop, d.style.length, d.style[0]]",
  "d.style.marginTop = '1px'; [d.style.margin, d.style.marginTop, d.style.cssText]",
  "d.style.cssText = 'color: red; width: 1px'; d.style.color = 'blue'; d.style.cssText", "d.style.color = 'nope'; d.style.cssText", "d.style.color = 'blue !important'; d.style.cssText",
  "d.style.setProperty('color', 'green', 'nope'); d.style.cssText", "d.style.setProperty('COLOR', 'green', 'IMPORTANT'); d.style.cssText", "d.style.setProperty('--x', ' a  b '); [d.style.getPropertyValue('--x'), d.style.cssText]",
  "d.style.setProperty('--x', ''); [d.style.getPropertyValue('--x'), d.style.cssText]", "d.style.setProperty('--y', ' '); [d.style.getPropertyValue('--y'), d.style.cssText]", "d.style.width = 5; d.style.width", "d.style.opacity = 0.5; d.style.opacity", "d.style.width = '5'; d.style.width", "d.style.zIndex = 3; d.style.zIndex",
  "d.style.cssText = 'color: red'; d.style.cssFloat = 'left'; [d.style.cssText, d.style.float]", "d.style.webkitTransform = 'none'; d.style.cssText", "d.style.background = 'url(x.png)'; [d.style.backgroundImage, d.style.background]",
  "d.setAttribute('style', 'COLOR:red;bogus:1'); [d.getAttribute('style'), d.style.cssText]", "d.style.width = '1px'; d.getAttribute('style')",
  "d.style.cssText = 'top: 1px; left: 2px'; d.style.inset = '3px'; d.style.cssText", "d.style.top = '4px'; d.style.cssText", "d.style.all = 'unset'; d.style.cssText", "[d.style.all, d.style.color, d.style.length > 100]", "d.style.all = ''; d.style.cssText",
  "d.style.parentRule", "d.removeAttribute('style'); d.style.cssText",
];

const show = "S = x => [...x.cssRules].map(r => r.cssText).join('|'); ";
exports.SHEETS = [
  show + "one = document.getElementById('one'); two = document.getElementById('two'); s = one.sheet; [document.styleSheets.length, document.styleSheets[0] === s, one.sheet === s, s.ownerNode === one, s.href, s.type, s.media.mediaText, two.sheet.media.mediaText, two.sheet.media.length, s.disabled, s.title, s.parentStyleSheet, s.ownerRule]",
  "S(s)", "[...s.cssRules].map(r => r.type)", "[...s.cssRules].map(r => r.constructor.name)", "[s.cssRules.length, s.cssRules === s.cssRules, s.cssRules[0] === s.cssRules[0], s.rules === s.cssRules, s.cssRules[99], s.cssRules.item(99)]",
  "r = s.cssRules[0]; [r.selectorText, r.style.color, r.style.margin, r.style.length, r.style.cssText, r.parentStyleSheet === s, r.parentRule, r.style.parentRule === r]",
  "m = s.cssRules[1]; [m.conditionText, m.media.mediaText, m.cssRules.length, m.cssRules[0].cssText, m.cssRules[0].parentRule === m]",
  "k = s.cssRules[3]; [k.name, k.cssRules.length, k.cssRules[0].keyText, k.cssRules[1].keyText, k.cssRules[1].style.top, k.cssRules[1].cssText]",
  "getComputedStyle(p).color", "r.style.color = 'blue'; [getComputedStyle(p).color, r.cssText, one.textContent.length]", "r.selectorText = '#d'; [getComputedStyle(p).color, getComputedStyle(d).color, r.cssText]", "r.selectorText = '(('; r.selectorText", "r.selectorText = 'p'; r.style.cssText = 'color: green'; getComputedStyle(p).color",
  "s.insertRule('p { color: teal }')", "[s.cssRules.length, getComputedStyle(p).color, s.cssRules[1] === r]", "s.insertRule('p { color: navy }', s.cssRules.length)", "getComputedStyle(p).color", "s.deleteRule(s.cssRules.length - 1); getComputedStyle(p).color",
  "m.insertRule('.m { width: 33px }', 1); getComputedStyle(p).width", "m.deleteRule(1); getComputedStyle(p).width", "m.media.mediaText = 'print'; [m.cssText, getComputedStyle(p).width]", "k.appendRule('60% { top: 1px }'); k.cssRules.length", "k.findRule('60%').cssText", "k.deleteRule('60%'); k.cssRules.length",
  "try { s.insertRule('p { color: red') } catch (e) { e.name + e.message }", "try { s.insertRule('') } catch (e) { e.name + e.message }", "try { s.insertRule('p {} b {}') } catch (e) { e.name + e.message }", "try { s.insertRule(':bad(( {}') } catch (e) { e.name + e.message }", "try { s.insertRule('p {}', 99) } catch (e) { e.name + e.message }", "try { s.deleteRule(99) } catch (e) { e.name + e.message }", "try { s.insertRule('@import \"a.css\";', 1) } catch (e) { e.name + e.message }", "try { s.insertRule() } catch (e) { e.name + e.message }",
  "s.disabled = true; [getComputedStyle(p).color, one.disabled, s.disabled]", "s.disabled = false; getComputedStyle(p).color", "two.sheet.media.mediaText = 'all'; [two.media, two.sheet.media.mediaText]", "two.disabled = true; two.sheet.disabled", "s.addRule('p', 'color: olive'); getComputedStyle(p).color", "s.removeRule(s.cssRules.length - 1); getComputedStyle(p).color",
  "n = document.createElement('style'); n.sheet", "document.head.append(n); n.sheet.insertRule('p { color: lime }'); [document.styleSheets.length, getComputedStyle(p).color, n.textContent]", "n.append(document.createTextNode('p { color: aqua }')); [n.sheet.cssRules.length, getComputedStyle(p).color]", "q = n.sheet; n.remove(); [n.sheet, document.styleSheets.length, getComputedStyle(p).color, q.ownerNode, q.cssRules.length]",
  "c = new CSSStyleSheet(); c.replaceSync('p { color: rgb(1, 2, 3) }'); [c.cssRules.length, c.ownerNode, c.href, c.media.mediaText, getComputedStyle(p).color, document.styleSheets.length]", "document.adoptedStyleSheets = [c]; [getComputedStyle(p).color, document.adoptedStyleSheets.length, document.adoptedStyleSheets[0] === c]", "c.replaceSync('p { color: rgb(4, 5, 6) }'); getComputedStyle(p).color", "c.insertRule('p { color: rgb(7, 8, 9) }', 1); getComputedStyle(p).color",
  "e = new CSSStyleSheet({ media: 'print' }); e.replaceSync('p { color: red }'); document.adoptedStyleSheets.push(e); [document.adoptedStyleSheets.length, getComputedStyle(p).color, e.media.mediaText]", "e.media.mediaText = 'screen'; getComputedStyle(p).color", "document.adoptedStyleSheets = document.adoptedStyleSheets.filter(x => x !== e); getComputedStyle(p).color", "document.adoptedStyleSheets = [c, e, c]; getComputedStyle(p).color", "document.adoptedStyleSheets = []; getComputedStyle(p).color",
  "try { document.adoptedStyleSheets = [s] } catch (e) { e.name + e.message }", "try { document.adoptedStyleSheets = [1] } catch (e) { e.name + e.message }", "try { s.replaceSync('') } catch (e) { e.name + e.message }", "c.replaceSync('@import \"x.css\"; p { color: red }'); S(c)", "typeof c.replace('p { top: 1px }').then", "S(c)", "try { CSSStyleSheet() } catch (e) { e.name + e.message }",
  "root = d.attachShadow({ mode: 'open' }); root.innerHTML = '<i>x</i><slot></slot>'; i = root.firstChild; c.replaceSync(':host { width: 77px } i { color: rgb(9, 9, 9) }'); root.adoptedStyleSheets = [c]; [getComputedStyle(d).width, getComputedStyle(i).color, getComputedStyle(p).color, root.adoptedStyleSheets.length, root.styleSheets.length]",
  "z = document.createElement('div'); zr = z.attachShadow({ mode: 'open' }); zr.adoptedStyleSheets = [c]; zr.innerHTML = '<i>x</i>'; document.body.append(z); [getComputedStyle(z).width, getComputedStyle(zr.firstChild).color]", "root.adoptedStyleSheets = []; [getComputedStyle(d).width === '77px', getComputedStyle(i).color, getComputedStyle(z).width]", "c.replaceSync('i { color: rgb(8, 8, 8) }'); [getComputedStyle(i).color, getComputedStyle(zr.firstChild).color, getComputedStyle(z).width === '77px']",
  "zr.append(Object.assign(document.createElement('style'), { textContent: 'i { color: rgb(1, 1, 1) }' })); [getComputedStyle(zr.firstChild).color, zr.styleSheets.length, document.styleSheets.length]",
  "c.replaceSync(`a:hover>b , .x  .y::before,[a=b],*{color:red}.p{color:red;&:hover{top:1px}.q &{left:0}width:1px}@media screen and (max-width:5px),print{a{top:0}}@supports not (display:foo){}@layer a,b;@container n (width>5px){a{top:1px}}@property --z{syntax:'*';inherits:false}@page{margin:1px}@scope (.a) to (.b){a{top:0}}@layer x{}@starting-style{a{top:0}}`); S(c)",
  "[...c.cssRules].map(r => [r.type, r.constructor.name].join()).join('|')",
  "[CSS.supports('display', 'grid'), CSS.supports('display: nope'), CSS.supports('(display: grid) and (color: red)'), CSS.supports('nope', '1'), CSS.supports('--x', '1'), CSS.escape('1a b'), CSS.escape('-'), CSS.escape('a\\u0000')]",
];
