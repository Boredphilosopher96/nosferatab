// Pages and what is done with them: [name, html, steps]. A step is a key or a script, which logs with
// `log(…)`. What it logged and what has focus afterwards counts, once the page is quiet.
const LOG = `<script>
window.L = []; const log = (...a) => { L.push(...a.map(String)); };
const st = () => { let d = document, out = ''; for (;;) { const a = d.activeElement; out += a ? a.id || a.localName : '-'; if (a?.shadowRoot?.activeElement) d = a.shadowRoot; else if (a?.localName === 'iframe' && a.contentDocument) { d = a.contentDocument; out += '>'; continue; } else return out; out += '/'; } };
</script>`;
const svg = (w, h, more = '') => `data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' width='${w}' height='${h}'${more}/>`;

const cases = [
  ['autofocus-first', '<input id=a><input id=b autofocus><input id=c autofocus>', ['']],
  ['autofocus-in-a-frame', '<iframe id=f srcdoc="<input id=a autofocus>"></iframe><p>x', ['']],
  ['inert-text', '<div id=x inert>foo<button id=b>k</button></div><p id=p>bar</p>', ['b.focus(); log(x.innerText)', 'getSelection().selectAllChildren(document.body); log(getSelection().toString().trim())', 'x.inert = false; b.focus()']],
  ['dialog-boxes', '<dialog id=d style="margin:0;padding:0;border:0;width:100px;height:40px">x</dialog>', ['d.showModal(); log(d.getBoundingClientRect().width, getComputedStyle(d).position, d.matches(":modal"))', 'd.close(); log(d.getBoundingClientRect().width)']],
  ['form-goes-in-a-task', '<iframe id=i name=t></iframe><form id=f target=t action="data:text/html,one"><input name=q value=1></form>', ['i.onload = () => log("load"); f.submit(); log("after")']],
  ['last-form-counts', '<iframe id=i name=t></iframe><form id=f target=t action="about:blank"><input id=q name=q value=1></form>', ['i.onload = () => log(i.contentWindow.location.search); f.submit(); q.value = 2; f.submit()']],
  ['hidden-charset', '<form id=f><input type=hidden name=_charset_ value=x><input name=t dirname=d dir=rtl value=v></form>', ['log(new URLSearchParams(new FormData(f)))']],
  ['options-by-number', '<select id=s><option>a<option>b</select>', ['s.options[1] = new Option("c"); s.options[3] = new Option("d"); log([...s.options].map(o => o.text).join())', 's.options[0] = null; log([...s.options].map(o => o.text).join())', 's.options.length = 1; log(s.length)', 'try { s.options[0] = 5 } catch (e) { log(e.name) }']],
  ['tab-from-where-it-was', '<button id=a>x</button><button id=b>x</button><button id=c>x</button>', ['b.focus()', 'b.remove()', 'Tab', 'Shift+Tab']],
  ['tab-after-blur', '<button id=a>x</button><button id=b>x</button><button id=c>x</button>', ['b.focus(); b.blur()', 'Tab']],
  ['tab-in-scopes', '<button id=a>x</button><div id=h><template shadowrootmode=open><button id=s2 tabindex=2>x</button><slot></slot><button id=s1 tabindex=1>x</button></template><button id=l2>x</button><button id=l1 tabindex=1>x</button></div><button id=b>x</button>', ['a.focus()', 'Tab', 'Tab', 'Tab', 'Tab', 'Tab', 'Shift+Tab', 'Shift+Tab']],
  ['tab-past-a-negative-host', '<button id=a>x</button><div id=h tabindex=-1><template shadowrootmode=open><button id=s>x</button></template></div><button id=b>x</button>', ['a.focus()', 'Tab']],
  ['module-addresses', '<script type=importmap>{"imports":{"m":"/lib/m.js","k/":"/kit/"}}</script><script type=module>log(import.meta.resolve("m"), import.meta.resolve("k/x.js"), import.meta.resolve("./y.js"));try{import.meta.resolve("no")}catch(e){log(e.name)}</script>', ['']],
  ['base', '<base id=b href="/one/" target=t><a id=a href=x>x</a><form id=f action=y></form>', ['log(a.href, f.action, document.baseURI)', 'b.href = "data:text/html,x"; log(a.href)', 'b.removeAttribute("href"); log(a.href)']],
  ['media-of-a-sheet', '<style id=s media=print>p{color:rgb(1,2,3)}</style><p id=p>x', ['window.k = s.sheet; log(getComputedStyle(p).color); s.media = "all"; log(getComputedStyle(p).color, k === s.sheet, s.sheet.media.mediaText)', 's.sheet.media.mediaText = "print"; log(getComputedStyle(p).color, s.media)']],
  ['titles', '<style title=A>p{color:rgb(1,0,0)}</style><style title=B>p{color:rgb(2,0,0)}</style><style>p{margin:0}</style><p id=p>x', ['log(getComputedStyle(p).color, [...document.styleSheets].map(s => s.disabled).join())', 'document.styleSheets[0].disabled = true; document.styleSheets[1].disabled = false; log(getComputedStyle(p).color)']],
  ['language-of-the-page', '<meta id=m http-equiv=content-language content=de><p id=p>x<p id=q lang=fr>x', ['log(p.matches(":lang(de)"), q.matches(":lang(de)"))', 'm.content = "es"; log(p.matches(":lang(de)"), p.matches(":lang(es)"))']],
  ['lists-of-another-window', '<iframe id=f srcdoc="<p>a<p>b<form><input name=n></form>"></iframe>', ['const d = f.contentDocument; log([...d.querySelectorAll("p")].length, d.forms[0].elements.n.name, d.getElementsByTagName("p").item(1).textContent, d.body.children instanceof f.contentWindow.HTMLCollection)']],
  ['image-choice', `<img id=i srcset="${svg(10, 10).replace(/ /g, '%20')} 1x, ${svg(40, 40).replace(/ /g, '%20')} 2x">`, ['log(i.naturalWidth, i.complete, i.currentSrc.includes("10"))', `i.srcset = ""; i.src = "${svg(7, 8)}"; log(i.complete); i.onload = () => log("load", i.naturalWidth)`]],
  ['image-in-a-picture', `<picture id=p><source id=s media="(max-width: 1px)" srcset="${svg(20, 20).replace(/ /g, '%20')}"><img id=i src="${svg(10, 10)}"></picture>`, ['log(i.width)', 'i.onload = () => log(i.width); s.media = "all"', 's.remove()']],
  ['decode', `<img id=i src="${svg(5, 5)}"><img id=n>`, ['i.decode().then(() => log("ok"), e => log(e.name))', 'n.src = "data:image/png,no"; n.decode().then(() => log("ok"), e => log(e.name))', 'const x = new Image(); x.decode().then(() => log("ok"), e => log(e.name))']],
  ['gone-window', '<iframe id=f></iframe>', ['const d = f.contentDocument; log(d.defaultView === f.contentWindow); f.remove(); log(d.defaultView)']],
  ['fullscreen-refused', '<div id=x>a</div><dialog id=d></dialog>', ['log(document.fullscreenEnabled, document.fullscreenElement); document.createElement("p").requestFullscreen().catch(e => log(e.name)); d.requestFullscreen().catch(e => log(e.name))', 'document.exitFullscreen().catch(e => log(e.name))']],
];
module.exports = { LOG, cases };
