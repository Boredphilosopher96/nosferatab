// Checks web workers, shared ones and channels on threads of their own, against a server of this script's:
//
//   node tools/workers-test.mjs out/nosferatab [ROUNDS]
//
// First what a page sees of its workers, then many pages at once that are closed while their workers
// compute, wait for the network or are just starting.
import { spawn } from 'node:child_process'
import http from 'node:http'
import assert from 'node:assert/strict'
import '../harness/runner/lib/paths.mjs'

const [program, rounds = '15'] = process.argv.slice(2)
setTimeout(() => { console.error('no end after 120 s'); process.exit(1) }, 120_000).unref()

const files = {
  '/page.html': `<!doctype html><script>
    window.go = (url, options) => new Promise((done) => {
      const w = window.w = new Worker(url, options)
      w.onmessage = (e) => done(e.data)
      w.onerror = (e) => { e.preventDefault(); done('error ' + e.message) }
    })</script>`,
  '/busy.js': 'onmessage = (e) => { const t = Date.now(); while (Date.now() - t < e.data); postMessage("done") }; postMessage("up")',
  '/loop.js': 'postMessage("up"); for (;;);',
  '/fetch.js': 'fetch("/data").then((r) => r.text()).then((t) => postMessage(t + " " + self.name))',
  '/imports.js': 'importScripts("/lib.js"); postMessage(lib())',
  '/lib.js': 'self.lib = () => "from lib"',
  '/module.js': 'import { x } from "/x.js"; postMessage("module " + x)',
  '/x.js': 'export const x = 5',
  '/echo.js': 'onmessage = (e) => postMessage(e.data)',
  '/outer.js': 'const w = new Worker("/fetch.js", { name: "inner" }); w.onmessage = (e) => postMessage("outer " + e.data)',
  '/throw.js': 'setTimeout(() => { throw new Error("oops") }, 5)',
  '/close.js': 'postMessage("bye"); close()',
  '/log.js': 'console.log("up", self.name); postMessage("up"); onmessage = (e) => { console.warn("got", e.data); throw new Error("no") }',
  '/logs.js': 'const w = new Worker("/log.js", { name: "in" }); w.onerror = (e) => e.preventDefault(); w.postMessage(1); console.log("out")',
  '/shared.js': `let n = 0; const all = new BroadcastChannel('all'); console.log('shared up')
    onconnect = ({ ports: [p] }) => { n++; p.onmessage = async ({ data }) => {
      if (data === 'end') return close()
      if (data === 'loop') for (;;);
      if (data === 'throw') throw new Error('shared oops')
      if (data === 'tell') return all.postMessage('from ' + name)
      p.postMessage([name, n, await (await fetch('/data')).text(), data])
    } }`,
  '/timer.js': 'let n = 0; const i = setInterval(() => { if (++n === 5) { clearInterval(i); postMessage("five") } }, 5)',
}
const server = http.createServer((request, response) => {
  const url = request.url.split('?')[0]
  if (url === '/data') {
    // A worker sends its page's cookies.
    setTimeout(() => response.end(/a=1/.test(request.headers.cookie ?? '') ? 'data' : 'no cookie'), 20)
  } else if (files[url]) {
    response.setHeader('content-type', url.endsWith('js') ? 'text/javascript' : 'text/html')
    if (url === '/page.html') response.setHeader('set-cookie', 'a=1')
    response.end(files[url])
  } else {
    response.statusCode = 404
    response.end()
  }
})
await new Promise((done) => server.listen(0, '127.0.0.1', done))
const base = `http://127.0.0.1:${server.address().port}`

const child = spawn(program, ['--remote-debugging-pipe'], { stdio: ['ignore', 'inherit', 'inherit', 'pipe', 'pipe'] })
let isEnding = false
const ended = new Promise((done) => child.on('exit', (code, signal) => {
  if (!isEnding) { console.error(`ended with ${signal ?? code}`); process.exit(1) }
  done(signal ?? code)
}))
let last = 0
let rest = ''
const waiting = new Map()
/** By session: what came for it. Workers have sessions of their own, below that of their maker. */
const heard = new Map()
child.stdio[4].on('data', (d) => {
  const parts = (rest + d).split('\0')
  rest = parts.pop()
  for (const text of parts) {
    const m = JSON.parse(text)
    if (!m.id) {
      if (!heard.has(m.sessionId)) heard.set(m.sessionId, [])
      heard.get(m.sessionId).push(m)
      continue
    }
    waiting.get(m.id)(m)
    waiting.delete(m.id)
  }
})
const ask = (method, params = {}, sessionId) => new Promise((done) => {
  waiting.set(++last, done)
  child.stdio[3].write(`${JSON.stringify({ id: last, method, params, sessionId })}\0`)
})
const evaluate = async (session, expression) =>
  (await ask('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true }, session)).result?.result.value
/** `beside` is a page whose browser context the new one shares. */
const open = async (beside) => {
  const browserContextId = beside?.browserContextId ?? (await ask('Target.createBrowserContext')).result.browserContextId
  const { targetId } = (await ask('Target.createTarget', { url: 'about:blank', browserContextId })).result
  const { sessionId } = (await ask('Target.attachToTarget', { targetId, flatten: true })).result
  await ask('Page.navigate', { url: `${base}/page.html` }, sessionId)
  while (await evaluate(sessionId, 'typeof go') !== 'function');
  return { session: sessionId, browserContextId, closePage: () => ask('Target.closeTarget', { targetId }), close: () => ask('Target.disposeBrowserContext', { browserContextId }) }
}

const { session, close } = await open()
const run = (expression) => evaluate(session, expression)
assert.equal(await run('go("/busy.js")'), 'up')
await run('window.later = new Promise((done) => w.onmessage = (e) => done(e.data)); w.postMessage(500); 0')
const start = performance.now()
assert.equal(await run('1 + 1'), 2)
assert(performance.now() - start < 250, 'a worker held up its page')
assert.equal(await run('later'), 'done')
assert.equal(await run('go("/loop.js")'), 'up')
assert.equal(await run('w.terminate(); 2 + 2'), 4)
assert.equal(await run('go("/fetch.js", { name: "n" })'), 'data n')
assert.equal(await run('go("/imports.js")'), 'from lib')
assert.equal(await run('go("/module.js", { type: "module" })'), 'module 5')
assert.equal(await run('go("/outer.js")'), 'outer data inner')
assert.equal(await run('go("/throw.js")'), 'error Uncaught Error: oops')
assert.equal(await run('go("/close.js")'), 'bye')
assert.equal(await run('go("/timer.js")'), 'five')
assert.match(await run('go("/missing.js")'), /^error/)
assert.equal(await run(`(async () => {
  const w = new Worker('/echo.js'), bytes = new Uint8Array(3e6)
  bytes[5] = 7
  let sum = 0
  for (let i = 0; i < 200; i++) sum += await new Promise((done) => { w.onmessage = (e) => done(e.data); w.postMessage(i) })
  const back = new Promise((done) => w.onmessage = (e) => done(new Uint8Array(e.data)[5]))
  w.postMessage(bytes.buffer, [bytes.buffer])
  return [sum, await back, bytes.length].join()
})()`), '19900,7,0')
// Blobs cross as copies, and an address made on one side works on the other.
assert.equal(await run(`(async () => {
  const w = new Worker(URL.createObjectURL(new Blob([\`onmessage = async ({ data: { file, url } }) => {
    const text = await file.text() + await (await fetch(url)).text()
    postMessage({ blob: new Blob([text, file.name]), url: URL.createObjectURL(new Blob(['theirs'])) })
  }\`])))
  const back = new Promise((done) => w.onmessage = (e) => done(e.data))
  w.postMessage({ file: new File(['x'.repeat(2e6)], 'a.txt'), url: URL.createObjectURL(new Blob(['ours'])) })
  const { blob, url } = await back
  return [blob instanceof Blob, blob.size, await blob.slice(-9).text(), await (await fetch(url)).text()].join()
})()`), 'true,2000009,oursa.txt,theirs')

// A driver gets a session for each worker before the worker's script runs, as Playwright asks for it.
{
  const auto = { autoAttach: true, waitForDebuggerOnStart: true, flatten: true }
  const until = async (test) => { while (!test()) await new Promise((done) => setTimeout(done, 5)); return test() }
  const page = await open()
  const all = (name, id) => (heard.get(id) ?? []).filter((m) => m.method === name).map((m) => m.params)
  /** Waits for a worker with this address below a session, and begins to listen. */
  const attach = async (parent, url, nth = 0) => {
    const { sessionId, targetInfo, waitingForDebugger } = await until(() => all('Target.attachedToTarget', parent).filter((p) => p.targetInfo.url === base + url)[nth])
    assert(targetInfo.type === 'worker' && waitingForDebugger)
    await ask('Runtime.enable', {}, sessionId)
    await ask('Target.setAutoAttach', auto, sessionId)
    assert.equal(all('Runtime.consoleAPICalled', sessionId).length, 0)
    await ask('Runtime.runIfWaitingForDebugger', {}, sessionId)
    return sessionId
  }
  const logged = (id) => all('Runtime.consoleAPICalled', id).map((p) => `${p.type} ${p.args.map((a) => a.value).join(' ')} ${p.stackTrace.callFrames[0].url.slice(base.length)}`)
  await ask('Target.setAutoAttach', auto, page.session)
  await evaluate(page.session, 'go("/logs.js"); 0')
  const outer = await attach(page.session, '/logs.js')
  const inner = await attach(outer, '/log.js')
  const [thrown] = await until(() => all('Runtime.exceptionThrown', inner).length && all('Runtime.exceptionThrown', inner))
  // As in Chromium: what was thrown has the message.
  assert.equal(thrown.exceptionDetails.text, 'Uncaught')
  assert.match(thrown.exceptionDetails.exception.description, /^Error: no/)
  assert.ok(thrown.exceptionDetails.url.endsWith('/log.js'))
  assert.deepEqual([logged(outer), logged(inner), logged(page.session)], [['log out /logs.js'], ['log up in /log.js', 'warning got 1 /log.js'], []])
  assert.equal(await evaluate(inner, 'new Promise((done) => setTimeout(() => done(name), 5))'), 'in')
  await until(() => all('Inspector.workerScriptLoaded', inner).length)
  // The end of a worker ends the sessions of those that it made.
  await evaluate(page.session, 'w.terminate()')
  await until(() => all('Target.detachedFromTarget', page.session).some((p) => p.sessionId === outer))
  await until(() => all('Target.detachedFromTarget', outer).some((p) => p.sessionId === inner))
  // One that waits for its driver goes on when the driver no longer cares, and one can end while it waits.
  await evaluate(page.session, 'window.first = go("/log.js"); go("/log.js"); w.terminate(); 0')
  await until(() => all('Target.attachedToTarget', page.session).length >= 2)
  await ask('Target.setAutoAttach', { ...auto, autoAttach: false }, page.session)
  assert.equal(await evaluate(page.session, 'first'), 'up')
  await page.close()
}

// Two pages of a context share channels and workers, and one of another context doesn't.
{
  const auto = { autoAttach: true, waitForDebuggerOnStart: true, flatten: true }
  const one = await open(), two = await open(one), other = await open()
  const start = (p, options = { name: 's' }) => evaluate(p.session, `(() => {
    window.heard = []; window.c = new BroadcastChannel('all'); c.onmessage = (e) => heard.push(e.data)
    window.s = new SharedWorker('/shared.js', ${JSON.stringify(options)}); s.onerror = () => heard.push('error')
    window.ask = (what) => new Promise((done) => { s.port.onmessage = (e) => done(e.data.join()); s.port.postMessage(what) })
    return ask('hi')
  })()`)
  const until = async (p, expression) => { while (!await evaluate(p.session, expression)) await new Promise((done) => setTimeout(done, 5)) }
  assert.equal(await start(one), 's,1,data,hi')
  assert.equal(await start(two), 's,2,data,hi')
  assert.equal(await start(other), 's,1,data,hi')
  await evaluate(one.session, 'c.postMessage({ from: "one", blob: new Blob(["xyz"]) }); s.port.postMessage("tell")')
  await until(two, 'heard.length === 2')
  await until(one, 'heard.length === 1')
  assert.deepEqual(await evaluate(two.session, 'heard.map((x) => x.from ?? x).sort()'), ['from s', 'one'])
  assert.equal(await evaluate(two.session, 'heard.find((x) => x.blob).blob.text()'), 'xyz')
  assert.deepEqual(await evaluate(other.session, 'heard'), [])
  // Other options for the same worker are an error. An error in the worker is none for its pages.
  assert.equal(await evaluate(two.session, 'new Promise((done) => { new SharedWorker("/shared.js", { name: "s", type: "module" }).onerror = (e) => done(e.type) })'), 'error')
  await evaluate(two.session, 's.port.postMessage("throw")')
  // The worker goes on without the page that began it.
  await one.closePage()
  assert.equal(await evaluate(two.session, 'ask("still")'), 's,2,data,still')
  assert.deepEqual(await evaluate(two.session, 'heard.length'), 2)
  // After its last page, the next one gets a new worker.
  await ask('Page.navigate', { url: `${base}/page.html?again` }, two.session)
  while (await evaluate(two.session, 'location.search') !== '?again' || await evaluate(two.session, 'typeof go') !== 'function');
  assert.equal(await start(two), 's,1,data,hi')
  await evaluate(two.session, 's.port.postMessage("end")')
  await new Promise((done) => setTimeout(done, 50))
  assert.equal(await start(two), 's,1,data,hi')

  // Clients get it as a target of the browser, and can hold it.
  await ask('Target.setAutoAttach', auto, two.session)
  await ask('Target.setAutoAttach', auto)
  const targets = () => (heard.get(undefined) ?? []).filter((m) => m.method === 'Target.attachedToTarget').map((m) => m.params).filter((p) => p.targetInfo.type === 'shared_worker')
  const later = evaluate(two.session, `(() => { const s = new SharedWorker('/shared.js', 'held'); s.port.postMessage(1); return new Promise((done) => { s.port.onmessage = (e) => done(e.data.join()) }) })()`)
  while (!targets().some((p) => p.waitingForDebugger)) await new Promise((done) => setTimeout(done, 5))
  const { sessionId, targetInfo } = targets().find((p) => p.waitingForDebugger)
  assert.equal(targetInfo.url, `${base}/shared.js`)
  await ask('Runtime.enable', {}, sessionId)
  await ask('Runtime.runIfWaitingForDebugger', {}, sessionId)
  assert.equal(await later, 'held,1,data,1')
  assert.equal(await evaluate(sessionId, 'name + n'), 'held1')
  assert.ok(heard.get(sessionId).some((m) => m.method === 'Runtime.consoleAPICalled' && m.params.args[0].value === 'shared up'))
  await ask('Target.setAutoAttach', { ...auto, autoAttach: false })
  // Pages close while the worker never ends its script.
  await evaluate(two.session, 's.port.postMessage("loop")')
  await two.close()
  await other.close()
  assert.ok(heard.get(undefined).some((m) => m.method === 'Target.detachedFromTarget' && m.params.sessionId === sessionId))
}

const kinds = ['go("/loop.js")', 'go("/fetch.js"); 0', 'go("/busy.js").then(() => { w.postMessage(20); return 0 })', 'go("/outer.js"); 0', 'go("/imports.js")', 'new Worker("/echo.js"); 0', 'go("/module.js", { type: "module" }); 0', 'new SharedWorker("/shared.js").port.postMessage("loop"); 0', 'new SharedWorker("/shared.js", "b").port.postMessage("tell"); new BroadcastChannel("all").postMessage(1); 0']
let pages = 0
await Promise.all(Array.from({ length: 8 }, async (_, who) => {
  for (let round = 0; round < Number(rounds); round++) {
    const p = await open()
    const picked = [0, 1, 2].map((i) => kinds[(who * 3 + round + i * 2) % kinds.length])
    await Promise.all(picked.map((k) => evaluate(p.session, k)))
    if (round % 3 === 0) assert.equal(await evaluate(p.session, 'go("/fetch.js", { name: "x" })'), 'data x')
    if (round % 3 === 1) await ask('Page.navigate', { url: `${base}/page.html` }, p.session)
    await p.close()
    pages++
  }
}))
assert.equal(await run('go("/fetch.js", { name: "last" })'), 'data last')
await run('go("/loop.js")')
isEnding = true
if (Number(rounds) % 2) await close()
child.stdio[3].end()
assert.equal(await ended, 0)
console.log(`a page's workers, and ${pages} pages closed with workers at work`)
process.exit(0)
