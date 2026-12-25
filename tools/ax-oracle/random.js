// Writes COUNT random pages in the form that generate.js reads, to find where our tree and Chromium's
// differ. The same seed gives the same pages. A page that shows a mistake goes into
// engine/inspect/ax_cases.txt.
//
//   node tools/ax-oracle/random.js <seed> <count>
let s = +process.argv[2] || 1; const count = +process.argv[3] || 100
s = Math.imul(s, 2654435761) | 0
const R = () => { s = (s + 0x6D2B79F5) | 0; let t = Math.imul(s ^ (s >>> 15), 1 | s); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296 }
const P = a => a[Math.floor(R() * a.length) % a.length]
const C = p => R() < p
const roles = 'alert alertdialog application article banner blockquote button caption cell checkbox code columnheader combobox complementary contentinfo definition deletion dialog document emphasis feed figure form generic grid gridcell group heading image img insertion link list listbox listitem log main mark marquee math menu menubar menuitem menuitemcheckbox menuitemradio meter navigation none note option paragraph presentation progressbar radio radiogroup region row rowgroup rowheader scrollbar search searchbox separator slider spinbutton status strong subscript superscript switch tab table tablist tabpanel term textbox time timer toolbar tooltip tree treegrid treeitem doc-chapter doc-noteref doc-bibliography bogus'.split(' ')
const inl = 'a b i em strong span span code abbr mark small sub sup del ins q cite time label button kbd s u dfn'.split(' ')
const blk = 'div div div p section article aside nav header footer main ul ol dl h1 h2 h3 h4 blockquote pre form fieldset table details figure address hgroup menu search dialog'.split(' ')
const voids = 'br hr img input input input select textarea progress meter svg wbr iframe output canvas'.split(' ')
const words = 'one two three four Red Green a b go x 1 2 save'.split(' ')
let ids = 0
const text = () => { let t = P(['', '', ' ', '\n ']); for (let n = 1 + Math.floor(R() * 2); n--;) t += P(words) + P(['', ' ', ' ', '  ', '\n']); return t }
function attrs(tag) {
  let a = ''
  if (C(.12)) a += ` role="${P(roles)}"`
  if (C(.08)) a += ` aria-label="${P(['', ' ', 'Lab', 'My  label '])}"`
  if (C(.05)) a += ` title="${P(['', 'Tip', 'one', ' two '])}"`
  if (C(.08)) a += ` id="i${ids++}"`
  if (C(.04)) a += ` aria-labelledby="i${Math.floor(R() * 8)} i${Math.floor(R() * 8)}"`
  if (C(.03)) a += ` aria-describedby="i${Math.floor(R() * 8)}"`
  if (C(.02)) a += ` aria-owns="i${Math.floor(R() * 8)}"`
  if (C(.03)) a += ` aria-hidden="${P(['true', 'false', ''])}"`
  if (C(.02)) a += ' hidden'
  if (C(.015)) a += ' inert'
  if (C(.04)) a += ` tabindex="${P(['0', '-1', 'x'])}"`
  if (C(.03)) a += ` style="${P(['display:none', 'visibility:hidden', 'visibility:visible', 'display:inline-block', 'display:block', 'display:inline', 'position:relative', 'display:flex', 'position:absolute', 'float:left', 'display:contents', 'white-space:pre', 'text-transform:uppercase', 'overflow:hidden;height:5px', 'display:list-item', 'list-style:none', 'list-style-type:upper-roman', 'display:grid'])}"`
  if (C(.02)) a += ` contenteditable="${P(['', 'true', 'false', 'plaintext-only'])}"`
  const st = { expanded: ['true', 'false', 'undefined', ''], checked: ['true', 'false', 'mixed'], selected: ['true', 'false'], pressed: ['true', 'false', 'mixed'], disabled: ['true', 'false'], readonly: ['true', 'false'], required: ['true'], invalid: ['true', 'false', 'spelling'], haspopup: ['true', 'menu', 'dialog', 'listbox', 'false'], level: ['1', '3', '0', '12'], live: ['polite', 'off', 'assertive'], atomic: ['true', 'false'], relevant: ['all'], busy: ['true'], modal: ['true', 'false'], multiselectable: ['true'], multiline: ['true'], orientation: ['vertical', 'horizontal'], valuenow: ['5', '50', '200', 'x'], valuemin: ['1'], valuemax: ['8'], valuetext: ['five'], roledescription: ['rd', ' '], keyshortcuts: ['K'], description: ['Dsc'], placeholder: ['ph'], autocomplete: ['list', 'none'], current: ['page'], controls: ['i1'] }
  if (C(.1)) { const k = P(Object.keys(st)); a += ` aria-${k}="${P(st[k])}"` }
  if (tag === 'a' && C(.7)) a += ' href="/l"'
  if ((tag === 'button' || tag === 'select' || tag === 'textarea' || tag === 'input' || tag === 'fieldset') && C(.12)) a += ' disabled'
  if (tag === 'label' && C(.5)) a += ` for="i${Math.floor(R() * 8)}"`
  if (tag === 'details' && C(.5)) a += ' open'
  if (tag === 'dialog' && C(.7)) a += ' open'
  if (tag === 'ol' && C(.3)) a += P([' start=4', ' reversed', ' type=i', ' type=A'])
  return a
}
function leaf(tag) {
  if (tag === 'br' || tag === 'hr' || tag === 'wbr') return `<${tag}${C(.2) ? attrs(tag) : ''}>`
  if (tag === 'img') return `<img${attrs(tag)}${C(.8) ? ' src="a.png"' : ''}${C(.6) ? ` alt="${P(['', 'Cat', ' ', 'A  b'])}"` : ''}>`
  if (tag === 'input') { const t = P(['text', 'checkbox', 'radio', 'submit', 'button', 'reset', 'range', 'number', 'email', 'search', 'password', 'hidden', 'color', 'file', 'image', 'tel', 'url', 'bogus'])
    let v = ''; if (C(.5)) v = ` value="${t === 'number' || t === 'range' ? P(['3', '7.5', 'x']) : t === 'color' ? P(['#ff0000', '#f00']) : P(['val', 'two  w', ''])}"`
    return `<input type=${t}${attrs(tag)}${v}${C(.15) ? ' checked' : ''}${C(.15) ? ' required' : ''}${C(.1) ? ' readonly' : ''}${C(.2) ? ' placeholder="Hint"' : ''}${C(.1) ? ' min=1 max=9' : ''}>` }
  if (tag === 'select') { let o = ''; for (let n = Math.floor(R() * 4); n--;) o += C(.2) ? `<optgroup label="${P(['G', ''])}"${C(.3) ? ' disabled' : ''}><option>${text()}</optgroup>` : `<option${C(.2) ? ' selected' : ''}${C(.15) ? ' disabled' : ''}${C(.15) ? ' label="Lb"' : ''}${C(.1) ? attrs('option') : ''}>${text()}`
    return `<select${attrs(tag)}${C(.25) ? ' multiple' : C(.15) ? ' size=3' : ''}${C(.2) ? ' required' : ''}>${o}</select>` }
  if (tag === 'textarea') return `<textarea${attrs(tag)}${C(.1) ? ' readonly' : ''}${C(.1) ? ' required' : ''}>${C(.5) ? text() : ''}</textarea>`
  if (tag === 'progress') return `<progress${attrs(tag)}${C(.5) ? ' value=".5"' : ''}></progress>`
  if (tag === 'meter') return `<meter${attrs(tag)} value="${P(['.2', '3'])}">${text()}</meter>`
  if (tag === 'svg') return `<svg${attrs(tag)} width=9 height=9>${C(.4) ? '<title>Sv</title>' : ''}${C(.3) ? '<desc>De</desc>' : ''}${P(['', '<path d="M0 0h5v5z"/>', '<g><rect width=3 height=3></rect></g>', '<text>tx</text>', '<g aria-label="gg"><circle r=3 /></g>', '<a href="/s"><text>lk</text></a>'])}</svg>`
  if (tag === 'canvas') return `<canvas${attrs(tag)}>${C(.3) ? text() : ''}</canvas>`
  if (tag === 'output') return `<output${attrs(tag)}>${text()}</output>`
  return `<iframe${attrs(tag)}></iframe>`
}
function inline(d) { let o = ''; for (let n = 1 + Math.floor(R() * 4); n--;) { const r = R(); if (r < .5 || d <= 0) o += text(); else if (r < .7) o += leaf(P(voids)); else { const t = P(inl); o += `<${t}${attrs(t)}>${inline(d - 1).replace(t === 'a' ? /<\/?a\b[^>]*>/g : /$^/, '').replace(t === 'button' ? /<\/?button\b[^>]*>/g : /$^/, '')}</${t}>` } if (C(.3)) o += P([' ', '\n', '']) } return o }
function block(d) {
  const t = P(blk), a = attrs(t), body = () => d > 0 && C(.6) ? blocks(d - 1) : inline(2)
  if (t === 'ul' || t === 'ol' || t === 'menu') { let o = ''; for (let n = 1 + Math.floor(R() * 3); n--;) o += `<li${attrs('li')}${C(.1) ? ' value=7' : ''}>${C(.7) ? inline(1) : body()}</li>${P(['', '\n'])}`; return `<${t}${a}>${o}</${t}>` }
  if (t === 'dl') return `<dl${a}><dt${attrs('dt')}>${text()}</dt><dd${attrs('dd')}>${inline(1)}</dd></dl>`
  if (t === 'p' || t === 'pre' || /^h\d/.test(t)) return `<${t}${a}>${inline(2)}</${t}>`
  if (t === 'table') { let o = C(.2) ? `<caption${attrs('caption')}>${text()}</caption>` : ''; const cell = () => { const c = P(['td', 'td', 'td', 'th']); return `<${c}${attrs(c)}${C(.05) ? ' scope=row' : ''}>${C(.9) ? inline(1) : ''}</${c}>` }
    const row = () => { let r = ''; for (let n = 1 + Math.floor(R() * 3); n--;) r += cell(); return `<tr${attrs('tr')}>${r}</tr>` }
    if (C(.2)) o += `<thead>${row()}</thead>`; for (let n = 1 + Math.floor(R() * 3); n--;) o += row()
    return `<table${a}${C(.2) ? ' border=1' : ''}>${o}</table>` }
  if (t === 'details') return `<details${a}>${C(.8) ? `<summary${attrs('summary')}>${inline(1)}</summary>` : ''}${body()}</details>`
  if (t === 'fieldset') return `<fieldset${a}>${C(.6) ? `<legend${attrs('legend')}>${inline(1)}</legend>` : ''}${body()}</fieldset>`
  if (t === 'figure') return `<figure${a}>${body()}${C(.6) ? `<figcaption>${inline(1)}</figcaption>` : ''}</figure>`
  return `<${t}${a}>${body()}</${t}>`
}
function blocks(d) { let o = ''; for (let n = 1 + Math.floor(R() * 3); n--;) o += (C(.8) ? block(d) : inline(1)) + P(['', '', '\n', ' ']); return o }
for (let i = 0; i < count; i++) { ids = 0; console.log(`#page r${process.argv[2]}.${i}\n<!DOCTYPE html>${blocks(2)}`) }
