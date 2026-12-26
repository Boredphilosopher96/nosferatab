#!/usr/bin/env node
// Signs in by hand through the live view of `nosferatab login`, with the pinned Chromium as the person's own
// browser, and then looks whether an agent's browser with the same profile is signed in. The servers and the
// made-up account are those of check.py.
//
//     node harness/idp/login-check.mjs out/nosferatab [FOLDER FOR PICTURES]
import { execFileSync, spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdirSync, rmSync } from 'node:fs';
import http from 'node:http';
import { createRequire } from 'node:module';
import net from 'node:net';
import path from 'node:path';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const { launch } = require('../../tools/pinned.js');

const program = path.resolve(process.argv[2]), pictures = process.argv[3];
const root = path.resolve('out/login-check');
rmSync(root, { recursive: true, force: true });
mkdirSync(root, { recursive: true });
const env = { ...process.env, NOSFERATAB_HOME: path.join(root, 'vault'), PWD: root };
let failed = 0;
// Nothing here takes a minute, so whatever still waits then never ends.
setTimeout(() => { console.log('FAIL  no end after 5 minutes, see the last line above'); for (const p of running) p.kill('SIGKILL'); process.exit(1) }, 300_000).unref();
const check = (name, good, detail = '') => {
  console.log((good ? 'ok    ' : 'FAIL  ') + name + (good ? '' : `: ${typeof detail === 'string' ? detail : JSON.stringify(detail)}`));
  if (!good) failed++;
};
const until = async (what, ms = 10000) => {
  for (const end = Date.now() + ms; Date.now() < end;) {
    const got = await what();
    if (got) return got;
    await new Promise(r => setTimeout(r, 10));
  }
  return null;
};

// The program

const running = new Set();
const start = async (command, ...args) => {
  const p = spawn(program, [command, ...args], { cwd: root, env, stdio: ['ignore', 'pipe', 'pipe'] });
  running.add(p);
  p.on('exit', () => running.delete(p));
  p.said = '';
  p.stdout.on('data', d => p.said += d);
  p.stderr.on('data', d => p.said += d);
  p.over = once(p, 'exit').then(([code]) => code);
  p.address = (await until(() => p.said.match(/(http|ws):\/\/127\S+/)))?.[0];
  if (!p.address) throw new Error('it did not start: ' + p.said);
  return p;
};
process.on('exit', () => { for (const p of running) p.kill('SIGKILL') });

/** Sends one request as it stands, and answers the head of what comes back. */
const raw = (port, lines, body = '') => new Promise(answer => {
  const s = net.connect(port, '127.0.0.1');
  let got = '';
  const end = () => { s.destroy(); answer(got) };
  s.on('data', d => { got += d; if (got.includes('\r\n\r\n')) setTimeout(end, 30) });
  s.on('close', end);
  s.write(lines.join('\r\n') + '\r\n\r\n' + body);
});
const UPGRADE = ['Upgrade: websocket', 'Connection: Upgrade', 'Sec-WebSocket-Version: 13', 'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ=='];

/** A person's browser with the live view open. */
const browser = await launch();
const look = async (address, options = {}) => {
  const context = await browser.newContext({ viewport: { width: 1000, height: 700 }, ...options });
  const view = await context.newPage();
  view.wrong = [];
  view.on('console', m => { if (m.type() === 'error') view.wrong.push(m.text()) });
  view.on('pageerror', e => view.wrong.push(String(e)));
  await view.addInitScript(() => {
    const draw = CanvasRenderingContext2D.prototype.drawImage;
    CanvasRenderingContext2D.prototype.drawImage = function (...a) { draw.apply(this, a); this.canvas.drawnAt = performance.now(); this.canvas.drawn = (this.canvas.drawn || 0) + 1 };
    addEventListener('mousedown', () => window.pressedAt = performance.now(), true);
  });
  await view.goto(address);
  await view.waitForFunction(() => document.getElementById('over').hidden);
  return view;
};
/** Clicks where the page has this box, in its own px. */
const click = async (view, b, o) => {
  const at = await view.locator('#page').boundingBox();
  await view.mouse.click(at.x + b.x + b.width / 2, at.y + b.y + b.height / 2, o);
};
const shot = async (view, name) => { if (pictures) await view.screenshot({ path: path.join(pictures, name + '.png') }) };

// A sign-in with name, password and code

const servers = spawn('python3', [fileURLToPath(new URL('check.py', import.meta.url)), program, '--servers'], { stdio: ['pipe', 'pipe', 'inherit'] });
const lines = createInterface({ input: servers.stdout })[Symbol.asyncIterator]();
const site = JSON.parse((await lines.next()).value);
const ask = async () => { servers.stdin.write('\n'); return JSON.parse((await lines.next()).value) };

const login = await start('login', site.shop + '/', '--profile', 'hand');
const { port, pathname } = new URL(login.address), host = `127.0.0.1:${port}`;
check('it prints an address with 128 random bits', /^\/[0-9A-F]{32}$/.test(pathname), login.said);

const get = (where, name = host) => raw(port, [`GET ${where} HTTP/1.1`, `Host: ${name}`]);
const page = await get(pathname);
check('the address has the page', page.startsWith('HTTP/1.1 200 ') && page.includes('<canvas'), page);
check('its headers keep it private', ['Referrer-Policy: no-referrer', 'Cache-Control: no-store', "default-src 'none'", "frame-ancestors 'none'"].every(h => page.includes(h)), page);
for (const where of ['/', '/json', '/json/version', '/json/list', '/devtools/browser', pathname.slice(0, -1) + (pathname.endsWith('0') ? '1' : '0'), pathname + '/', pathname + '?x'])
  check(`there is nothing at ${where.length > 30 ? 'an address that is almost right' : where}`, (await get(where)).startsWith('HTTP/1.1 404 '));
for (const name of ['evil.test', `evil.test:${port}`, `localhost:${port}`, '127.0.0.1', `127.0.0.1:${port}.evil.test`])
  check(`it doesn't answer to the name ${name.replace(port, 'PORT')}`, (await get(pathname, name)).startsWith('HTTP/1.1 403 '));
check('nor without a name', (await raw(port, [`GET ${pathname} HTTP/1.1`])).startsWith('HTTP/1.1 403 '));
const dial = (where, origin) => raw(port, [`GET ${where} HTTP/1.1`, `Host: ${host}`, ...UPGRADE, ...origin ? ['Origin: ' + origin] : []]);
for (const origin of ['http://evil.test', 'null', `http://localhost:${port}`, `https://${host}`, ''])
  check(`the socket refuses ${origin.replace(port, 'PORT').replace(port, 'PORT') || 'a missing origin'}`, (await dial(pathname + '/live', origin)).startsWith('HTTP/1.1 403 '));
for (const where of ['/live', '/devtools/browser', '/devtools/browser/' + pathname.slice(1), '/devtools/page/1', pathname])
  check(`there is no socket at ${where.length > 30 ? 'the drivers\' place' : where}`, (await dial(where, 'http://' + host)).startsWith('HTTP/1.1 404 '));

const view = await look(login.address);
check('a second viewer is refused', (await dial(pathname + '/live', 'http://' + host)).startsWith('HTTP/1.1 404 '));
const refused = await view.evaluate(async () => {
  const calls = ['Runtime.evaluate', 'Runtime.enable', 'Page.navigate', 'Page.captureScreenshot', 'Page.addScriptToEvaluateOnNewDocument', 'DOM.describeNode', 'Target.createTarget', 'Target.getTargets', 'Network.getCookies', 'Storage.getCookies', 'Tracing.start', 'IO.read', 'Nosferatab.signIn', 'Nosferatab.fillSecret', 'Browser.getVersion'];
  const heard = [];
  const listen = e => { const m = JSON.parse(e.data); if (m.id >= 9000) heard[m.id - 9000] = m.error?.code };
  socket.addEventListener('message', listen);
  calls.forEach((method, i) => socket.send(JSON.stringify({ id: 9000 + i, method, params: { expression: '1', url: 'about:blank' } })));
  while (heard.filter(x => x).length < calls.length) await new Promise(r => setTimeout(r, 10));
  return heard;
});
check('the socket takes no other calls', refused.length === 15 && refused.every(c => c === -32601), refused);

// Where the fields are, as a person would see it. The same page in Chromium has them in the same places.
const twin = await browser.newPage({ viewport: { width: 1000, height: 660 } });
await twin.goto(site.idp + '/sso');
const box = s => twin.locator(s).boundingBox();
const bar = async () => ({ host: await view.locator('#host').textContent(), safe: await view.locator('#safe').textContent(), title: await view.locator('#title').textContent(), path: await view.locator('#path').textContent() });
const at = await until(async () => { const b = await bar(); return b.title === 'Acme sign-in' && b });
check('the bar shows the real address, its title, and that it is not encrypted', at?.host === new URL(site.idp).host && at.safe === 'Not encrypted' && at.path.startsWith('/sso?to='), await bar());
await click(view, await box('#who'));
await view.keyboard.type('Sam@acme.tesst');
await view.keyboard.press('Backspace');
await view.keyboard.press('Backspace');
await view.keyboard.type('t');
await view.keyboard.press('Home');
await view.keyboard.press('Delete');
await view.keyboard.type('s');
await shot(view, 'name');
await view.keyboard.press('Enter');
await until(async () => (await ask()).sent.some(x => x.includes('who=sam')));
await twin.evaluate(() => { document.querySelector('#who').hidden = true; document.querySelector('#pass').hidden = false });
await view.waitForTimeout(150);
await click(view, await box('#pass'));
await view.keyboard.type(site.password);
await view.waitForTimeout(100);
await shot(view, 'password');
await click(view, await box('button'));
check('the password arrives as it was typed', await until(async () => (await ask()).sent.some(x => x.startsWith('POST /pass') && new URLSearchParams(x.split(' ')[2]).get('pass') === site.password)));
await twin.evaluate(() => { document.querySelector('#pass').hidden = true; document.querySelector('#code').hidden = false });
await view.waitForTimeout(150);
await click(view, await box('#code'));
await view.keyboard.type((await ask()).code);
await view.keyboard.press('Enter');
check('the sign-in leads to the app', await until(async () => { const b = await bar(); return b.host === new URL(site.shop).host && b.title === 'shop' }), await bar());
await shot(view, 'signed-in');
check('nothing went wrong in the view', !view.wrong.length, view.wrong);
await view.locator('#done').click();
check('Done ends the program well', await login.over === 0 && login.said.includes('Saved.'), login.said);
await shot(view, 'done');
check('what it said holds no password', !login.said.includes(site.password));
await view.waitForTimeout(1500);
check('the view stays with its last words', await view.locator('#head').textContent() === 'Done');
await view.context().close();

const agent = await start('serve', '--port', '0', '--profile', 'hand');
const driver = await chromium.connectOverCDP(agent.address);
const tab = await driver.contexts()[0].newPage();
await tab.goto(site.wiki + '/');
check('an agent with the profile is signed in, also at a second app', await tab.title() === 'wiki', await tab.title());
await (await driver.newBrowserCDPSession()).send('Browser.close').catch(() => {});
await agent.over;

// Hands and eyes, on a page that tells what it got

const states = [];
let cookies = [], sent = [];
const own = http.createServer((q, r) => {
  // A form without a script, in a frame of another origin.
  if (q.url === '/around') return r.end(`<!doctype html><title>around</title><style>body{margin:0}iframe{position:absolute;left:50px;top:40px;border:0}</style><iframe width=400 height=200 src="${home.replace('127.0.0.1', 'localhost')}form"></iframe>`);
  if (q.url === '/form') return r.end('<!doctype html><style>body{margin:0}input,button{position:absolute;left:20px;top:20px;width:200px;height:30px}button{top:70px}</style><form method=post action=/sent><input name=pass type=password><button>Go</button></form>');
  if (q.url === '/sent') { let s = ''; q.on('data', d => s += d); q.on('end', () => { sent.push(s); r.end('<!doctype html><script>top.location = "/next"</script>') }); return }
  if (q.method === 'POST') { let s = ''; q.on('data', d => s += d); q.on('end', () => { states.push(JSON.parse(s)); r.end('{}') }); return }
  if (q.url === '/gone') return q.socket.destroy();
  cookies.push(q.headers.cookie || '');
  r.setHeader('Content-Type', 'text/html');
  r.setHeader('Set-Cookie', 'visited=1; Path=/; Max-Age=9999');
  r.end(q.url === '/next' ? '<title>next</title>next' : `<!doctype html><title>&lt;b>hands&lt;/b></title><style>body{margin:0;height:3000px;font:16px sans-serif}
    #flip{position:absolute;left:20px;top:20px;width:200px;height:60px;background:#080}#flip.on{background:#00f}
    #text{position:absolute;left:20px;top:100px;width:400px;height:30px}#area{position:absolute;left:20px;top:150px;width:400px;height:80px}
    #code{position:absolute;left:20px;top:250px}#code input{width:20px}a{position:absolute;left:20px}#next{top:300px}#popup{top:330px}#gone{top:360px}</style>
    <div id=flip></div><input id=text><textarea id=area></textarea><div id=code><input maxlength=1><input maxlength=1><input maxlength=1></div>
    <a id=next href=/next>next</a><a id=popup href=/next target=_blank>popup</a><a id=gone href=/gone>gone</a><script>
    const $ = s => document.querySelector(s), log = [];
    const tell = () => fetch('/state', { method: 'POST', body: JSON.stringify({ log, text: $('#text').value, area: $('#area').value, chosen: $('#text').value.slice($('#text').selectionStart, $('#text').selectionEnd), code: [...document.querySelectorAll('#code input')].map(i => i.value).join(','), focus: document.activeElement.id, y: scrollY, dpr: devicePixelRatio, width: innerWidth }) });
    $('#flip').onmousedown = () => $('#flip').classList.toggle('on');
    $('#code').onpaste = e => { e.preventDefault(); [...e.clipboardData.getData('text')].forEach((c, i) => document.querySelectorAll('#code input')[i].value = c) };
    for (const t of ['click', 'dblclick', 'contextmenu', 'keydown']) addEventListener(t, e => log.push(t + ' ' + (e.key ? [e.ctrlKey && 'ctrl', e.metaKey && 'meta', e.altKey && 'alt', e.shiftKey && 'shift', e.key].filter(x => x).join('+') : e.button)));
    for (const t of ['keyup', 'mouseup', 'dblclick', 'scroll', 'input', 'paste', 'resize']) addEventListener(t, () => setTimeout(tell, 0));
    tell();</script>`);
}).listen(0, '127.0.0.1');
await once(own, 'listening');
const home = `http://127.0.0.1:${own.address().port}/`;
const hands = await start('login', home, '--profile', 'hands');
const v = await look(hands.address, { deviceScaleFactor: 2, colorScheme: 'dark' });
const state = f => until(() => { const s = states.at(-1); return s && f(s) && s }, 3000);
check('the picture has all the pixels of a retina display', await state(s => s.dpr === 2 && s.width === 1000) && await until(() => v.evaluate(() => document.getElementById('page').width === 2000)), states.at(-1));
check('a title is only ever text', await until(async () => await v.locator('#title').textContent() === '<b>hands</b>'));
await shot(v, 'retina-dark');

const FLIP = { x: 20, y: 20, width: 200, height: 60 }, TEXT = { x: 20, y: 100, width: 400, height: 30 };
const times = [];
for (let i = 0; i < 21; i++) {
  await v.evaluate(() => { window.pressedAt = 0 });
  const color = () => v.evaluate(() => { const c = document.getElementById('page'); return [...c.getContext('2d').getImageData(80, 80, 1, 1).data].slice(0, 3).join() });
  const was = await color();
  await v.evaluate(() => {
    const c = document.getElementById('page'), pen = c.getContext('2d'), was = String(pen.getImageData(80, 80, 1, 1).data);
    window.took = 0;
    const id = setInterval(() => { if (window.pressedAt && String(pen.getImageData(80, 80, 1, 1).data) !== was) { window.took = c.drawnAt - window.pressedAt; clearInterval(id) } }, 1);
  });
  await click(v, FLIP);
  times.push(await until(() => v.evaluate(() => window.took)));
  await v.waitForTimeout(40);
}
times.sort((a, b) => a - b);
check('a click shows in the picture', times.every(t => t), times);
console.log(`--    from a click to the new picture: ${times[10].toFixed(0)} ms, at most ${times[20].toFixed(0)} ms (2000x1320 px)`);

await click(v, TEXT);
await v.keyboard.type('héllo Wörld (1+1) ~');
check('text arrives', await state(s => s.text === 'héllo Wörld (1+1) ~'), states.at(-1));
await click(v, { x: 24, y: 100, width: 20, height: 30 }, { clickCount: 2 });
check('a double click selects a word', await state(s => s.chosen === 'héllo' && s.log.some(x => x.startsWith('dblclick'))), states.at(-1));
await v.keyboard.press('Control+a');
await v.keyboard.press('Backspace');
check('Select all and Backspace empty it', await state(s => s.text === ''), states.at(-1));
await v.evaluate(() => { const d = new DataTransfer(); d.setData('text/plain', 'from <b>elsewhere</b>'); keys.dispatchEvent(new ClipboardEvent('paste', { clipboardData: d, bubbles: true, cancelable: true })) });
check('Paste comes as text', await state(s => s.text === 'from <b>elsewhere</b>'), states.at(-1));
await v.keyboard.press('Tab');
await v.keyboard.type('one');
await v.keyboard.press('Enter');
await v.keyboard.type('two');
await v.keyboard.press('ArrowUp');
await v.keyboard.press('Shift+ArrowRight');
check('Tab, Enter and arrows work', await state(s => s.focus === 'area' && s.area === 'one\ntwo' && s.log.includes('keydown shift+ArrowRight')), states.at(-1));
await v.keyboard.insertText('かな');
check('text of an input method arrives', await state(s => s.area.includes('かな')), states.at(-1));
await v.keyboard.press('Tab');
await v.evaluate(() => { const d = new DataTransfer(); d.setData('text/plain', '123'); keys.dispatchEvent(new ClipboardEvent('paste', { clipboardData: d, bubbles: true, cancelable: true })) });
check('a pasted code spreads over its boxes', await state(s => s.code === '1,2,3'), states.at(-1));
await click(v, FLIP, { button: 'right' });
check('a right click is one', await state(s => s.log.includes('contextmenu 2')), states.at(-1));
await v.mouse.wheel(0, 500);
// Chromium halves what Playwright asks for when the display has two px for one.
check('the wheel scrolls', await state(s => s.y === 250), states.at(-1));
await v.mouse.wheel(0, -900);
await state(s => s.y === 0);
await v.setViewportSize({ width: 800, height: 600 });
check('the page follows the size of the window', await state(s => s.width === 800), states.at(-1));
await shot(v, 'small-dark');
await click(v, { x: 20, y: 360, width: 30, height: 18 });
check('a page that does not load says so', await until(async () => /Can't load http.*gone/.test(await v.locator('#note').textContent())), await v.locator('#note').textContent());
await shot(v, 'problem');
await click(v, { x: 20, y: 300, width: 30, height: 18 });
check('a link leads on, and the note is gone', await until(async () => await v.locator('#title').textContent() === 'next' && await v.locator('#note').isHidden()));
await v.locator('#back').click();
check('Back goes back', await until(async () => (await v.locator('#path').textContent()) === '/'));
const loads = cookies.length;
await v.locator('#again').click();
check('Reload loads again', await until(() => cookies.length > loads));
await v.reload();
await v.waitForFunction(() => document.getElementById('over').hidden);
check('the view comes back after its own reload', true);
check('nothing went wrong in the view', !v.wrong.length, v.wrong);
hands.kill('SIGINT');
check('Ctrl-C saves as well', await hands.over === 0 && hands.said.includes('Saved.'), hands.said);
await until(async () => await v.locator('#over').isVisible());
await shot(v, 'ended');
cookies = [];
const again = await start('login', home, '--profile', 'hands');
await until(() => cookies.length);
check('the next browser has the cookie', cookies[0] === 'visited=1', cookies);
again.kill('SIGTERM');
check('a stop from outside is a good end too', await again.over === 0, again.said);
const inside = await start('login', home + 'around', '--profile', 'hands');
const w = await look(inside.address);
await until(async () => await w.locator('#title').textContent() === 'around');
await w.waitForTimeout(300);
await click(w, { x: 70, y: 60, width: 200, height: 30 });
await w.keyboard.type('made up');
await w.waitForTimeout(100);
await shot(w, 'frame');
await click(w, { x: 70, y: 110, width: 200, height: 30 });
check('a form in a frame of another site takes what a person types, and the browser sends it', await until(() => sent[0]) === 'pass=made+up', sent);
await w.locator('#done').click();
await inside.over;
if (process.platform === 'linux') {
  const orphan = await start('login', home, '--profile', 'hands');
  process.kill(Number(execFileSync('pgrep', ['-P', orphan.pid])), 'SIGKILL');
  await new Promise(r => setTimeout(r, 200));
  orphan.kill('SIGINT');
  check('it says so when nothing could be saved', await orphan.over === 1 && orphan.said.includes('could not be saved') && !orphan.said.includes('Saved.'), orphan.said);
}

await browser.close();
own.close();
own.closeAllConnections();
servers.stdin.end();
rmSync(root, { recursive: true, force: true });
console.log(failed ? `${failed} failed` : 'all good');
process.exit(failed ? 1 : 0);
