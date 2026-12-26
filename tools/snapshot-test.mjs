// Checks that a page which starts from the snapshot in the shipped program is like one that ran the
// setup scripts itself: every object that a script can reach from its global object has the same
// properties, and what they do is the same.
//
//   node tools/snapshot-test.mjs PLAIN SHIPPED
//
// PLAIN comes from `blood build nosferatab.main`, which has no snapshot, and SHIPPED from tools/build.sh.
import { spawn } from 'node:child_process'
import assert from 'node:assert/strict'

const [plain, shipped] = process.argv.slice(2)
if (!shipped) throw new Error('usage: snapshot-test.mjs PLAIN SHIPPED')
setTimeout(() => { console.error('no end after 120 s'); process.exit(1) }, 120_000).unref()

// Names everything that can be reached, and sorts, because the order of the globals may differ.
const REACHABLE = `(() => {
  // The first use of a name may load what defines it, and the snapshot has some of that already.
  for (const key of Reflect.ownKeys(globalThis)) try { globalThis[key] } catch {}
  const seen = new Set(), lines = [], queue = [[globalThis, 'global']];
  while (queue.length) {
    const [o, path] = queue.shift();
    if (seen.has(o)) continue;
    seen.add(o);
    const source = typeof o === 'function' ? Function.prototype.toString.call(o).length : '';
    lines.push([path, typeof o, Object.prototype.toString.call(o), source, Object.isExtensible(o)].join(' '));
    const proto = Object.getPrototypeOf(o);
    if (proto) queue.push([proto, path + '.__proto__']);
    for (const key of Reflect.ownKeys(o).sort((a, b) => String(a) < String(b) ? -1 : 1)) {
      const d = Object.getOwnPropertyDescriptor(o, key), name = path + '.' + String(key);
      if (!d) continue;
      lines.push([name, d.writable, d.enumerable, d.configurable].join(' '));
      for (const part of ['value', 'get', 'set']) if (Object(d[part]) === d[part]) queue.push([d[part], name + '!' + part]);
    }
  }
  return lines.sort().join('\\n');
})()`

// Spoils everything that can be reached.
const SPOIL = `(() => {
  const { ownKeys, getOwnPropertyDescriptor, getPrototypeOf, defineProperty, deleteProperty } = Reflect;
  const seen = new Set(), queue = [globalThis], has = Set.prototype.has.bind(seen), add = Set.prototype.add.bind(seen);
  const objects = [];
  for (let i = 0; i < queue.length; i++) {
    const o = queue[i];
    if (o === null || (typeof o !== 'object' && typeof o !== 'function') || has(o)) continue;
    add(o);
    objects[objects.length] = o;
    queue[queue.length] = getPrototypeOf(o);
    for (const key of ownKeys(o)) {
      const d = getOwnPropertyDescriptor(o, key);
      if (d) { queue[queue.length] = d.value; queue[queue.length] = d.get; queue[queue.length] = d.set }
    }
  }
  const random = '' + Math.random();
  for (let i = 0; i < objects.length; i++) {
    try { defineProperty(objects[i], 'spoiled', { value: { at: i }, enumerable: true }) } catch {}
    if (i % 3 === 0 && objects[i] !== globalThis) try { for (const key of ownKeys(objects[i])) if (key !== 'spoiled') deleteProperty(objects[i], key) } catch {}
  }
  return random;
})()`

const BEHAVIOR = `(async () => {
  const out = {};
  const check = (name, f) => { try { out[name] = String(f()) } catch (e) { out[name] = e.name + ': ' + e.message } };
  check('document', () => [document === document, document.nodeType, document instanceof HTMLDocument, window === self]);
  check('nodes', () => { const d = document.createElement('div'); d.innerHTML = '<p a=1>x</p>'; document.body.append(d); return [d.firstChild.outerHTML, d instanceof HTMLDivElement, d.isConnected] });
  check('error', () => { try { document.querySelector('[') } catch (e) { return [e instanceof DOMException, e.code, e.message, DOMException.prototype.constructor === DOMException] } });
  check('constructor', () => new Node());
  check('receiver', () => Object.getOwnPropertyDescriptor(Node.prototype, 'nodeType').get.call({}));
  check('events', () => { let n = 0; const t = new EventTarget(); t.addEventListener('a', () => n++); t.dispatchEvent(new Event('a')); return n });
  check('elements', () => { customElements.define('x-a', class extends HTMLElement { connectedCallback() { this.textContent = 'hi' } }); const e = document.createElement('x-a'); document.body.append(e); return e.outerHTML });
  check('names', () => { const f = document.createElement('form'); f.id = 'named'; document.body.append(f); return named === f });
  check('style', () => { document.body.style.color = 'red'; return getComputedStyle(document.body).color });
  check('parts', () => [typeof CSS.supports, document.createTreeWalker(document.body).nextNode()?.nodeName, document.fonts.size, document.timeline === document.timeline, new TextEncoder().encode('é').length]);
  check('animation', () => { const a = document.body.animate({ opacity: [0, 1] }, 100); return [a.timeline === document.timeline, a.effect.target === document.body, document.getAnimations().length] });
  check('url', () => new URL('/a?b=1', 'http://x.y').searchParams.get('b'));
  check('numbers', () => new Intl.NumberFormat('de').format(1234.5));
  out.fetch = await fetch('data:text/plain,hey').then(r => r.text());
  out.timer = await new Promise(r => setTimeout(() => r('fired'), 1));
  out.channel = await new Promise(r => { const c = new MessageChannel(); c.port1.onmessage = e => r(e.data); c.port2.postMessage(5) });
  out.observer = await new Promise(r => { new MutationObserver(l => r(l.length)).observe(document.body, { childList: true }); document.body.append('x') });
  const body = 'postMessage([typeof document, typeof fetch, typeof URL, self.constructor.name, Object.getOwnPropertyNames(self).sort()])';
  out.worker = await new Promise(r => { const w = new Worker(URL.createObjectURL(new Blob([body]))); w.onmessage = e => r(String(e.data)); w.onerror = e => r('failed: ' + e.message) });
  out.uncaught = await new Promise(r => { addEventListener('error', e => r(e.message)); setTimeout(() => { throw new Error('thrown') }) });
  return JSON.stringify(out);
})()`

async function ask(program) {
  const server = spawn(program, ['serve', '--port', '0'], { stdio: ['ignore', 'inherit', 'pipe'] })
  server.on('exit', (code, signal) => { if (!signal) { console.error(`${program} ended with ${code}`); process.exit(1) } })
  let log = ''
  const address = await new Promise((done) => server.stderr.on('data', (d) => {
    log += d
    const m = /listening on (ws:\S+)/.exec(log)
    if (m) done(m[1])
  }))
  const socket = new WebSocket(address)
  await new Promise((done, fail) => { socket.onopen = done; socket.onerror = fail })
  let last = 0
  const waiting = new Map(), worlds = []
  socket.onmessage = ({ data }) => {
    const m = JSON.parse(data)
    if (m.method === 'Runtime.executionContextCreated') worlds.push(m.params.context)
    waiting.get(m.id)?.(m)
  }
  const call = (method, params = {}, sessionId = undefined) => new Promise((done) => {
    waiting.set(++last, (m) => done(m.result))
    socket.send(JSON.stringify({ id: last, method, params, sessionId }))
  })
  const answers = {}
  // V8 copies its contexts from the third on. What scripts did to other pages must not show in them,
  // and some copies are gone by then.
  const randoms = new Set(), pages = 12
  for (let i = 0; i < pages; i++) {
    const { targetId } = await call('Target.createTarget', { url: 'data:text/html,<body>hi' })
    const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true })
    const { result } = await call('Runtime.evaluate', { expression: SPOIL, returnByValue: true }, sessionId)
    randoms.add(result.value)
    if (i % 2) await call('Target.closeTarget', { targetId })
  }
  assert.equal(randoms.size, pages, 'Math.random is the same in two pages')
  const { targetId } = await call('Target.createTarget', { url: 'data:text/html,<body>hi' })
  const { sessionId } = await call('Target.attachToTarget', { targetId, flatten: true })
  const evaluate = async (expression, contextId) => {
    const r = await call('Runtime.evaluate', { expression, contextId, returnByValue: true, awaitPromise: true }, sessionId)
    assert.equal(typeof r?.result?.value, 'string', JSON.stringify(r))
    return r.result.value
  }
  await call('Page.enable', {}, sessionId)
  await call('Runtime.enable', {}, sessionId)
  const { frameTree } = await call('Page.getFrameTree', {}, sessionId)
  await call('Page.createIsolatedWorld', { frameId: frameTree.frame.id, worldName: 'other' }, sessionId)
  await evaluate("'awake'")
  const other = worlds.findLast((w) => w.name === 'other')
  assert(other, 'the isolated world never came')
  for (const [world, id] of [['page', undefined], ['isolated', other.id]]) {
    answers[`${world}: reachable`] = (await evaluate(REACHABLE, id)).split('\n')
    answers[`${world}: behavior`] = Object.entries(JSON.parse(await evaluate(BEHAVIOR, id))).map((e) => e.join(' = '))
  }
  // Two copies share no state.
  answers.random = await evaluate('String(Math.random())')
  socket.close()
  server.kill()
  return answers
}

const [a, b, again] = [await ask(plain), await ask(shipped), await ask(shipped)]
assert.notEqual(b.random, again.random, 'Math.random repeats')
let count = 0
for (const name of Object.keys(a)) {
  if (name === 'random') continue
  const [left, right] = [new Set(a[name]), new Set(b[name])]
  const lost = a[name].filter((l) => !right.has(l)), added = b[name].filter((l) => !left.has(l))
  assert(!lost.length && !added.length, `${name}:\n- ${lost.slice(0, 20).join('\n- ')}\n+ ${added.slice(0, 20).join('\n+ ')}`)
  count += a[name].length
}
console.log(`ok: ${count} facts are the same`)
process.exit(0)
