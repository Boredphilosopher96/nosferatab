// Each scenario gets the browser and a server's address and answers what one round does.
// A round must leave nothing behind, so memory that stays is a leak.
import { readFileSync } from 'node:fs';
import { deflateSync, crc32 } from 'node:zlib';

const assets = new URL('../../harness/fixtures/assets/', import.meta.url);

function png(side, rgb) {
  const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type), data]);
    const out = Buffer.alloc(body.length + 8);
    out.writeUInt32BE(data.length);
    body.copy(out, 4);
    out.writeUInt32BE(crc32(body), body.length + 4);
    return out;
  };
  const head = Buffer.alloc(13);
  head.writeUInt32BE(side); head.writeUInt32BE(side, 4); head[8] = 8; head[9] = 2;
  const row = Buffer.alloc(1 + side * 3);
  for (let i = 1; i < row.length; i++) row[i] = rgb[(i - 1) % 3];
  return Buffer.concat([Buffer.from('\x89PNG\r\n\x1a\n', 'latin1'), chunk('IHDR', head), chunk('IDAT', deflateSync(Buffer.concat(Array(side).fill(row)))), chunk('IEND', Buffer.alloc(0))]);
}

const page = (body, head = '') => ['text/html', `<!doctype html><title>t</title>${head}<body>${body}`];
const list = Array.from({ length: 60 }, (_, i) => `<li class="c${i % 7}">Row ${i} <b>bold</b></li>`).join('');

export const files = {
  '/a': page(`<ul>${list}</ul><script>document.body.dataset.a = document.querySelectorAll('li').length</script>`, '<style>li{padding:2px}.c1{color:red}.c2 b{margin:3px}</style>'),
  '/b': page(`<p>Other</p><div>${list}</div><script>window.x = Array(1000).fill(1)</script>`, '<style>div{display:flex;flex-wrap:wrap}</style>'),
  '/font.woff2': ['font/woff2', readFileSync(new URL('fonts/inter-400.woff2', assets))],
  '/red.png': ['image/png', png(200, [255, 0, 0])],
  '/font': page('<p>Text in the font</p>', '<style>@font-face{font-family:F;src:url(/font.woff2)}p{font:20px F}</style>'),
  '/image': page('<img src="/red.png"><div style="width:100px;height:100px;background:url(/red.png)"></div>'),
  '/frames': page('<iframe src="/a"></iframe><iframe srcdoc="<p>in</p>"></iframe>'),
  '/worker.js': ['text/javascript', 'onmessage = e => postMessage(e.data); setInterval(() => {}, 5)'],
};

/** A page is opened, does something and is closed. */
const visit = (path, source = '', more) => async (b, url) => async i => {
  const p = await b.page();
  if (path) await p.go(url + path);
  if (source) await p.run(source.replaceAll('$URL', url));
  if (more) await more(p, i);
  await p.close();
};
/** One page lives on and does something again and again. */
const stay = (setup, round) => async (b, url) => {
  const p = await b.page();
  await p.go(`${url}/a`);
  if (setup) await p.run(setup.replaceAll('$URL', url));
  // In a block, so that a constant can be declared again.
  return typeof round === 'string' ? i => p.run(/^(const|for|history)/.test(round) ? `{${round}}`.replaceAll('$I', i).replaceAll('$URL', url) : round.replaceAll('$I', i).replaceAll('$URL', url)) : i => round(p, i, url);
};
const letGo = async (p, i) => { if (i % 25 === 0) { await p.send('Runtime.discardConsoleEntries'); await p.send('Runtime.releaseObjectGroup', { objectGroup: 'console' }); } };
const shot = p => p.send('Page.captureScreenshot', { format: 'png' });

export const scenarios = {
  // Pages that come and go.
  page: visit(),
  'page with content': visit('/a'),
  context: async (b, url) => async () => {
    const { browserContextId } = await b.send('Target.createBrowserContext');
    const p = await b.page(browserContextId);
    await p.go(`${url}/a`);
    await p.run('document.cookie = "a=b"; localStorage.x = 1');
    await b.send('Target.disposeBrowserContext', { browserContextId });
  },
  navigate: stay('', async (p, i, url) => { await p.go(`${url}/${i % 2 ? 'a' : 'b'}`); }),
  'navigate to new addresses': stay('', async (p, i, url) => { await p.go(`${url}/a?${i}`); }),
  reload: stay('', p => p.reload()),
  'canvas page': visit('/a', `for (let i = 0; i < 4; i++) { const c = document.body.appendChild(document.createElement('canvas')); c.width = c.height = 300;
    const x = c.getContext('2d'); x.fillText('hi', 5, 20); x.fillRect(1, 1, 30, 30); x.getImageData(0, 0, 10, 10); c.toDataURL(); }`, shot),
  'image page': visit('/image', '', shot),
  'font page': visit('/font', 'document.fonts.ready.then(() => 1)', shot),
  'frames page': visit('/frames'),
  'worker page': visit('/a', `if (window.Worker) { const w = new Worker('/worker.js'); new Promise(r => { w.onmessage = () => r(1); w.onerror = () => r(0); w.postMessage(1); setTimeout(r, 300) }) }`),
  'busy page': visit('/a', `const big = Array(20000).fill(0).map((_, i) => ({ i }));
    for (const e of document.querySelectorAll('li')) { e.big = big; e.addEventListener('click', () => e.big); e.onclick = () => big; }
    window.gone = document.querySelector('ul'); gone.remove(); gone.firstChild.click();
    setInterval(() => big, 1); setTimeout(() => big, 1e6); requestAnimationFrame(function f() { requestAnimationFrame(f) });
    new MutationObserver(() => big).observe(document.body, { childList: true, subtree: true });
    new ResizeObserver(() => big).observe(document.body); new IntersectionObserver(() => big).observe(document.body);
    matchMedia('(width > 1px)').addEventListener('change', () => big); new Promise(() => big);
    addEventListener('resize', () => big); const { port1, port2 } = new MessageChannel(); port1.onmessage = () => big; port2.postMessage(1); 1`),
  'network page': visit('/a', `for (let i = 0; i < 3; i++) { fetch('/hang?' + i).catch(() => {}); fetch('/drip').then(r => r.text()).catch(() => {}); }
    const x = new XMLHttpRequest(); x.open('GET', '/hang'); x.send();
    const w = new WebSocket('$URL/ws'.replace('http', 'ws')); new Promise(r => { w.onopen = w.onerror = () => r(1) })`),
  // Bodies that nobody reads. Their servers have to wait.
  'unread page': visit('/a', `Promise.all([1, 2, 3].map(() => fetch('/flood'))).then(all => { window.all = all; return new Promise(r => setTimeout(r, 50)) })`),
  'screencast page': visit('/a', '', async p => {
    let frames = 0;
    const off = p.on(m => { if (m.method === 'Page.screencastFrame') { frames++; p.send('Page.screencastFrameAck', { sessionId: m.params.sessionId }).catch(() => {}); } });
    await p.send('Page.startScreencast', { format: 'jpeg', quality: 50 });
    await p.run('new Promise(r => { document.body.style.background = "red"; setTimeout(r, 30) })');
    await p.send('Page.stopScreencast');
    off();
  }),
  // One page that lives long.
  evaluate: stay('', '[1, 2, { a: $I }]'),
  'new source': stay('', '(function f$I() { return "$I".length + $I })()'),
  screenshot: stay('', async (p, i) => { await p.run(`document.body.style.paddingTop = '${i % 50}px'`); await shot(p); }),
  // V8 keeps what it told a client of until the client lets go, in Chromium too.
  console: stay('', async (p, i) => { await p.run(`for (let i = 0; i < 20; i++) console.log("message ${i}", i, { a: i }, document.body); 1`); await letGo(p, i); }),
  exceptions: stay('', async (p, i) => { await letGo(p, i); await p.send('Runtime.evaluate', { objectGroup: 'console', expression: `setTimeout(() => { throw new Error('late ${i}') }); Promise.reject(new Error('r${i}')); null.x${i}` }); await p.run('new Promise(r => setTimeout(r))'); }),
  'object handles': stay('', async (p, i) => {
    const { result } = await p.send('Runtime.evaluate', { expression: 'document.querySelector("ul")', objectGroup: 'g' });
    await p.send('DOM.describeNode', { objectId: result.objectId });
    await p.send('Runtime.callFunctionOn', { objectId: result.objectId, functionDeclaration: 'function() { return this.children }', objectGroup: 'g' });
    if (i % 100 === 99) await p.send('Runtime.releaseObjectGroup', { objectGroup: 'g' });
  }),
  input: stay('document.body.prepend(Object.assign(document.createElement("input"), { id: "i" })); i.focus()', async (p, i) => {
    await p.send('Input.dispatchMouseEvent', { type: 'mouseMoved', x: i % 500, y: i % 300 });
    await p.send('Input.insertText', { text: 'abc' });
    if (i % 20 === 19) await p.run('i.value = ""');
  }),
  history: stay('', 'history.pushState({ a: $I }, "", "#h$I"); if ($I % 40 === 39) history.go(-1)'),
  storage: stay('', 'for (let i = 0; i < 20; i++) { localStorage.setItem("k" + i, "v$I".repeat(100)); sessionStorage["$I" + i] = "x"; sessionStorage.removeItem("$I" + i); }'),
  requests: stay('', 'fetch("/red.png?$I").then(r => r.arrayBuffer()).then(b => URL.revokeObjectURL(URL.createObjectURL(new Blob([b]))))'),
  sockets: stay('', 'new Promise(r => { const w = new WebSocket("$URL/w".replace("http", "ws")); w.onopen = () => { w.close(); r() }; w.onerror = () => r() })'),
  frames: stay('', `new Promise(r => { const f = document.createElement('iframe'); f.srcdoc = '<p>$I</p>'; f.onload = () => { f.remove(); r() }; document.body.append(f); setTimeout(() => { f.remove(); r() }, 50) })`),
  timers: stay('', 'const t = []; for (let i = 0; i < 100; i++) t.push(setTimeout(() => {}, 1e6), setInterval(() => {}, 1e6)); t.forEach(clearTimeout); new Promise(r => setTimeout(r))'),
  detached: stay('', `for (let i = 0; i < 30; i++) { const d = document.createElement('div'); d.innerHTML = '<p a$I="1">text $I <b>b</b></p>'; d.self = d; d.onclick = () => d;
    d.addEventListener('x', () => d); const r = document.createRange(); r.selectNode(d.firstChild); d.querySelectorAll('b'); d.dispatchEvent(new Event('x')); }`),
  canvas: stay('', `const c = document.createElement('canvas'); c.width = 200 + $I % 50; const x = c.getContext('2d'); x.font = (10 + $I % 40) + 'px serif'; x.fillText('text $I', 10, 50);
    const g = x.createLinearGradient(0, 0, 9, 9); g.addColorStop(0, 'red'); x.fillStyle = g; x.fillRect(0, 0, 50, 50); x.drawImage(c, 5, 5); x.getImageData(0, 0, 200, 100); document.body.append(c); c.offsetWidth; c.remove()`),
  styles: stay('', `const s = document.createElement('style'); s.textContent = '.r$I { width: $Ipx; --v$I: 1; font-size: ' + (10 + $I % 97 / 7) + 'px; background: url("/x$I.png") } @keyframes k$I { to { left: $Ipx } }';
    document.head.append(s); const e = document.querySelector('li'); e.className = 'r$I'; getComputedStyle(e).width; e.style.cssText = 'margin-left: $Ipx; color: rgb($I 1 2)'; e.offsetTop; s.remove()`),
  // A dashboard: a virtual table, text that changes, a chart, unique names.
  dashboard: stay(`document.body.innerHTML = '<style>#t div{display:flex;height:20px}#t span{flex:1;overflow:hidden}.up{color:green}</style><h1 id=h></h1><div id=t></div><div id=chart></div>';
    window.tick = n => {
      h.textContent = 'Total ' + n * 17 % 100003 + ' at ' + n;
      const rows = []; for (let r = 0; r < 25; r++) { const d = document.createElement('div'); d.id = 'row-' + (n + r); d.dataset.key = n + ':' + r;
        for (let c = 0; c < 6; c++) { const s = document.createElement('span'); s.textContent = (n * 31 + r * 7 + c) % 9973 / 100 + ' u' + (n + r); if (c % 2) s.className = 'up'; s.style.width = n % 1000 + c + 'px'; s.onclick = () => d; d.append(s); } rows.push(d); }
      t.replaceChildren(...rows);
      chart.innerHTML = '<svg width=300 height=100><path d="M0 0 ' + Array.from({ length: 30 }, (_, i) => 'L' + i * 10 + ' ' + (n * i) % 100).join(' ') + '" stroke=red fill=none /></svg>';
      return t.offsetHeight + t.lastChild.getBoundingClientRect().top; }`, async (p, i) => { await p.run(`tick(${i})`); if (i % 10 === 0) await shot(p); }),
};

/** The same through `nosferatab mcp`. */
export const mcpScenarios = {
  'mcp pages': async (b, url) => async i => {
    await b.tool('open', { url: `${url}/a`, page: 2 });
    await b.tool('screenshot', { page: 2 });
    await b.tool('evaluate', { source: 'document.title', page: 2 });
    await b.tool('close', { page: 2 });
  },
  'mcp one page': async (b, url) => {
    await b.tool('open', { url: `${url}/a` });
    return async i => {
      await b.tool('evaluate', { source: `console.log("m${i}"); document.querySelector('li').textContent = 'Row ${i}'` });
      await b.tool('snapshot');
      await b.tool('style', { target: 'li', properties: ['color'] });
      await b.tool('logs', { since: i });
      await b.tool('act', { steps: [{ do: 'wait', ms: 20 }] });
      await b.tool('perf');
    };
  },
  'mcp reopen': async (b, url) => async i => { await b.tool('open', { url: `${url}/${i % 2 ? 'a' : 'b'}` }); },
};
