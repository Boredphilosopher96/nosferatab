// Asks real Chromium what setHTML and its relatives do, for the V8 tests to compare.
// Run from the repository root: node tools/dom-oracle/markup.js [EXECUTABLE]
const { chromium } = require('playwright');
const fs = require('fs');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\$/g, '$$$$') + '"';
const PAGE = '<!doctype html><title>Page</title><body>';
const SETUP = `div = (html = '', name = 'div') => { const e = document.createElement(name); e.innerHTML = html; return e };
T = f => { try { return f() } catch (e) { return e.name + ': ' + e.message } };
log = []; class XA extends HTMLElement { constructor() { super(); log.push('new') } connectedCallback() { log.push('in ' + this.childNodes.length) } disconnectedCallback() { log.push('out') } }
customElements.define('x-a', XA);
go = f => { R = 'waiting'; f().then(v => R = v, e => R = e.name + ': ' + e.message); return 0 }; 0`;
const HOSTILE = '<p onclick=x() id=a>t<script>x()</script></p><a href="java\\nscript:x()">1</a><svg><a xlink:href=javascript:x()><use href=#a></use>u</a><set attributeName=href to=javascript:x()></set></svg><iframe srcdoc=x></iframe><template><img src=x: onerror=x()></template><x-y>y</x-y><!--c-->';
// One that begins with "go" answers with what its promise gives.
const CASES = [
  `d = div('old'); d.setHTML(${JSON.stringify(HOSTILE).replace('\\\\n', '\\n')}); d.innerHTML`,
  `d.setHTML(${JSON.stringify(HOSTILE).replace('\\\\n', '\\n')}, { sanitizer: {} }); d.innerHTML`,
  `d.setHTMLUnsafe('<b onclick=x()>1</b><i>2</i>', { sanitizer: { removeElements: ['i'] } }); d.innerHTML`,
  `d.setHTMLUnsafe('<p><template shadowrootmode=open shadowrootserializable><b>s</b></template>t</p>'); [d.innerHTML, d.getHTML({ serializableShadowRoots: true }), d.firstChild.shadowRoot.innerHTML]`,
  `d.setHTML('<p><template shadowrootmode=open><b>s</b></template>t</p>', { sanitizer: { elements: ['p', 'template', 'b'] } }); [d.innerHTML, d.firstChild.shadowRoot === null]`,
  `s = document.createElement('div').attachShadow({ mode: 'open' }); s.setHTML('<i onclick=1>a</i>'); s.appendHTML('b'); s.prependHTML('<u>c'); s.innerHTML`,
  `d = div('<b>1</b>x<!--c-->'); d.firstChild.beforeHTML('<i>2</i>'); d.lastChild.afterHTML('3'); d.childNodes[2].replaceWithHTML('<u onclick=x()>4</u>'); d.prependHTML('5'); d.appendHTML('<script>6</script>7'); d.innerHTML`,
  `d.firstChild.replaceWithHTMLUnsafe('<b onclick=y()>5</b>'); d.appendHTMLUnsafe('<script>x()</script>'); d.innerHTML`,
  `[T(() => div().beforeHTML('a')), T(() => document.documentElement.afterHTML('a')), T(() => d.setHTML()), T(() => d.setHTML('a', { sanitizer: 'x' })), T(() => d.setHTML('a', { sanitizer: { elements: ['a', 'a'] } })), T(() => document.createElement('script').setHTML('a'))]`,
  `x = Document.parseHTML('<title>t</title><body onload=x()><script>1</script><p>2'); [x.documentElement.outerHTML, x.title, x.URL, x.contentType]`,
  `x = Document.parseHTMLUnsafe('<div><template shadowrootmode=open>s</template></div><script>1</script>'); [x.body.innerHTML, x.querySelector('div').shadowRoot.innerHTML]`,
  `ran = []; d = document.createElement('div'); document.body.append(d); d.setHTMLUnsafe('<script>ran.push(1)</script>'); d.appendHTMLUnsafe('<script>ran.push(2)</script>', { runScripts: true }); d.setHTML('<script>ran.push(3)</script>', { runScripts: true }); ran`,
  `n = new Sanitizer({}); [n.get(), new Sanitizer().get().elements.length, new Sanitizer('default').get().comments, T(() => new Sanitizer('x')), T(() => new Sanitizer({ elements: [], removeElements: [] }))]`,
  `n = new Sanitizer({ elements: ['p', { name: 'b', attributes: ['id'] }], attributes: ['title'], comments: true }); [n.allowElement('i'), n.allowElement('i'), n.removeElement('p'), n.replaceElementWithChildren('u'), n.allowAttribute('id'), n.removeAttribute('title'), n.setComments(false), n.setDataAttributes(true), n.removeUnsafe(), n.get()]`,
  `n = new Sanitizer({ removeElements: ['p'], removeAttributes: ['id'] }); [n.removeUnsafe(), n.get().removeElements.map(e => e.name), n.get().removeAttributes.length > 90, n.allowElement('p'), n.get().removeElements.map(e => e.name)]`,
  `log = []; d.setHTML('<x-a>1</x-a>'); d.setHTMLUnsafe('<x-a>1</x-a><x-a></x-a>'); d.appendHTML('<x-a></x-a>', { sanitizer: {} }); log`,
  `m = new MutationObserver(() => {}); m.observe(d, { childList: true, subtree: true }); d.setHTMLUnsafe('<b><i></i></b>1'); d.prependHTML('2'); m.takeRecords().map(r => [r.addedNodes.length, r.removedNodes.length, r.previousSibling?.nodeName, r.nextSibling?.nodeName])`,
  `[...Object.getOwnPropertyNames(Element.prototype), ...Object.getOwnPropertyNames(ShadowRoot.prototype), ...Object.getOwnPropertyNames(CharacterData.prototype), ...Object.getOwnPropertyNames(DocumentType.prototype), ...Object.getOwnPropertyNames(Document)].filter(k => /html/i.test(k)).sort()`,
  `go(async () => { const d = div('old'), w = d.streamHTML().getWriter(), r = [d.innerHTML]; for (const c of ['<b>1', '</', 'b>&am', 'p;<scr', 'ipt>x</script><i onclick=x()>2']) { await w.write(c); r.push(d.innerHTML) } await w.close(); return [...r, d.innerHTML] })`,
  `go(async () => { const d = div('<a></a>'), w = d.firstChild.streamBeforeHTMLUnsafe().getWriter(); await w.write('<u onclick=x()>1'); await w.write('2'); const r = [d.innerHTML]; d.lastChild.remove(); try { await w.write('</u>3') } catch (e) { r.push(e.name) } return [...r, d.innerHTML] })`,
  `go(async () => { ran = []; d.textContent = ''; const w = d.streamAppendHTMLUnsafe({ runScripts: true }).getWriter(); await w.write('<p>1</p><script>ran.push(d.innerHTML)'); ran.push('-'); await w.write('</script><p>2'); await w.close(); return [ran, d.innerHTML] })`,
  `go(async () => { ran = []; for (const o of [undefined, { runScripts: false }]) { const w = d.streamHTMLUnsafe(o).getWriter(); await w.write('<script>ran.push(1)</script>'); await w.close() } const w = d.streamHTML({ runScripts: true }).getWriter(); await w.write('<script>ran.push(2)</script>'); await w.close(); return ran })`,
  `go(async () => { const d = div(); await new ReadableStream({ start(c) { for (const x of ['<p>a', 'b</p>', '<!--c-->']) c.enqueue(x); c.close() } }).pipeTo(d.streamHTML()); return d.innerHTML })`,
  `go(async () => { log = []; const w = d.streamHTMLUnsafe().getWriter(); await w.write('<x-a>1'); log.push('-'); await w.write('<x-a></x-a>'); await w.abort('no'); return [log, d.innerHTML] })`,
  `go(async () => { const w = div().streamHTML().getWriter(); await w.close(); await w.write('x') })`,
  // Trusted types, without and with a policy that asks for them.
  `tt = trustedTypes; p = tt.createPolicy('p', { createHTML: (...a) => a.join(), createScript: s => s, createParserOptions: o => o }); h = p.createHTML('<b>1', 2); [h + '', JSON.stringify(h), h instanceof TrustedHTML, tt.isHTML(h), tt.isScript(h), tt.emptyHTML + '', p.name, tt.defaultPolicy, T(() => p.createScriptURL('')), T(() => new TrustedHTML)]`,
  `k = 3; [eval(p.createScript('k + 1')), (() => { const k = 5; return eval(p.createScript('k + 1')) })(), typeof eval(h), new Function(p.createScript('return 7'))()]`,
  `d.setHTMLUnsafe(p.createHTML('<i>1</i><u>2</u>'), p.createParserOptions({ sanitizer: { removeElements: ['u'] } })); d.innerHTML`,
  `[tt.getAttributeType('script', 'src'), tt.getAttributeType('a', 'onclick'), tt.getAttributeType('a', 'href'), tt.getPropertyType('div', 'innerHTML'), tt.getPropertyType('iframe', 'srcdoc')]`,
  `meta = document.createElement('meta'); meta.httpEquiv = 'Content-Security-Policy'; meta.content = "img-src *; require-trusted-types-for 'script'"; document.head.append(meta); meta.remove(); d = document.createElement('div'); document.body.append(d); [T(() => { d.innerHTML = '1' }), T(() => { d.outerHTML = null }), T(() => d.insertAdjacentHTML('beforeend', '1')), T(() => d.appendHTMLUnsafe('1')), T(() => d.streamHTMLUnsafe()), T(() => d.setHTMLUnsafe('1', { runScripts: true })), T(() => d.setHTML('2')), d.innerHTML]`,
  `d.innerHTML = p.createHTML('<b>3</b>'); d.appendHTMLUnsafe('4', p.createParserOptions()); d.innerHTML`,
  `log = []; ran = []; options = o => o; tt.createPolicy('default', { createHTML: (...a) => (log.push(a), a[0] + '!'), createParserOptions: (o, ...a) => (log.push([o.runScripts, 'sanitizer' in o, ...a]), options(o)) }); d.innerHTML = '5'; d.firstChild.beforeHTMLUnsafe('6', { sanitizer: 'default' }); options = o => ({ runScripts: true }); d.innerHTML = '<script>ran.push(7)</script>'; options = () => null; [T(() => { d.innerHTML = '8' }), d.innerHTML, ran, log]`,
];
(async () => {
  const browser = await chromium.launch(process.argv[2] ? { executablePath: process.argv[2] } : {});
  const page = await browser.newPage();
  await page.setContent(PAGE);
  await page.evaluate(c => (0, eval)(c), SETUP);
  const rows = [[SETUP, '0']];
  const ask = async code => rows.push([code, JSON.stringify(await page.evaluate(c => (0, eval)(c), code))]);
  for (const code of CASES) {
    await ask(code);
    if (code.startsWith('go(')) { await page.waitForTimeout(100); await ask('R') }
  }
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('tests/markup_data_tests.blood', [
    `/// What setHTML and its relatives do in Chromium ${version}. Written by`, '/// tools/dom-oracle/markup.js. Do not edit.', 'namespace nosferatab', '',
    `priv const MARKUP: [(str, str); ${rows.length}] = [`, ...rows.map(r => `    (${q(r[0])}, ${q(r[1])})`), ']', ''].join('\n'));
  console.log(version, rows.length);
})();
