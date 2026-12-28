// Checks that a failed check in the engine ends one page and nothing else:
//
//   node tools/crash-test.mjs out/nosferatab [TIMES]
//   NT_TEST_TRAP=1 tools/build.sh out/trap && node tools/crash-test.mjs out/trap [TIMES] --in-call
//
// The second one also fails a check while a script of the page is running, in a call from V8, both directly
// and in an event handler that another call runs.
// It also checks that a program which the system ends says so first.
// Before that it checks that scripts never read a tree that was freed, see freed.mjs.
// The program must come from tools/build.sh. chrome://crash trips a check on purpose, as it does in
// Chromium.
import { spawn } from 'node:child_process'
import assert from 'node:assert/strict'
import '../harness/runner/lib/paths.mjs'
import { checkFreed } from './freed.mjs'

const [program, times = '20'] = process.argv.slice(2).filter((a) => a !== '--in-call')
const inCall = process.argv.includes('--in-call')
const CRASH = "document.createElement('p').setAttribute('x', 'crash in this call')"
const CRASHES = [CRASH, `addEventListener('x', () => { ${CRASH} }); dispatchEvent(new Event('x')); globalThis.after = 1`]
if (!inCall) checkFreed(program)
const server = spawn(program, ['serve', '--port', '0'], { stdio: ['ignore', 'inherit', 'pipe'] })
const ended = new Promise((done) => server.on('exit', (code, signal) => done(signal ?? code)))
const limit = setTimeout(() => { server.kill(); throw new Error('no end after 60 s') }, 60_000)
let log = ''
let isEnding = false
ended.then((code) => { if (!isEnding) { console.error(`${log}\nended with ${code}`); process.exit(1) } })
const address = await new Promise((done) => {
  server.stderr.on('data', (d) => {
    log += d
    const m = /listening on (ws:\S+)/.exec(log)
    if (m) done(m[1])
  })
})

const socket = new WebSocket(address)
await new Promise((done, fail) => { socket.onopen = done; socket.onerror = fail })
let last = 0
const waiting = new Map()
const events = []
socket.onmessage = ({ data }) => {
  const m = JSON.parse(data)
  if (m.id) waiting.get(m.id)(m)
  else events.push(m)
}
const ask = (method, params = {}, sessionId) => new Promise((done) => {
  waiting.set(++last, done)
  socket.send(JSON.stringify({ id: last, method, params, sessionId }))
})
const newContext = async () => (await ask('Target.createBrowserContext')).result.browserContextId
const newPage = async (browserContextId) => {
  const { targetId } = (await ask('Target.createTarget', { url: 'about:blank', browserContextId })).result
  return (await ask('Target.attachToTarget', { targetId, flatten: true })).result.sessionId
}
const evaluate = (page, expression) => ask('Runtime.evaluate', { expression, returnByValue: true }, page)

const neighbor = await newPage(await newContext())
await evaluate(neighbor, 'globalThis.kept = 41')
for (let i = 0; i < Number(times); i++) {
  const context = await newContext()
  const page = await newPage(context)
  if (inCall && i % 3 < 2) await evaluate(page, CRASHES[i % 3])
  else assert.equal((await ask('Page.navigate', { url: 'chrome://crash' }, page)).error?.message, 'Target crashed')
  assert.equal((await evaluate(page, '1')).error?.message, 'Target crashed')
  assert(events.some((e) => e.method === 'Inspector.targetCrashed' && e.sessionId === page))
  assert.equal((await evaluate(await newPage(context), '6 * 7')).result.result.value, 42)
  await ask('Target.disposeBrowserContext', { browserContextId: context })
}
assert.equal((await evaluate(neighbor, 'kept + 1')).result.result.value, 42)
if (inCall) assert.equal((await evaluate(neighbor, "document.body.setAttribute('x', 'y'); document.body.getAttribute('x')")).result.result.value, 'y')
if (inCall) {
  // A worker has a thread and a runtime of its own. Its page only hears of the end.
  const WORKER = "onmessage = () => postMessage('still here'); try { URL.createObjectURL(new Blob([], { type: 'crash/in-this-call' })) } catch {}"
  const heard = await ask('Runtime.evaluate', { awaitPromise: true, returnByValue: true, expression: `new Promise((done) => {
    const w = new Worker(URL.createObjectURL(new Blob([${JSON.stringify(WORKER)}])))
    w.onerror = (e) => { e.preventDefault(); done(e.message) }
    w.onmessage = (e) => done(e.data)
    w.postMessage(0)
  })` }, neighbor)
  assert.match(heard.result.result.value, /The worker crashed/)
  assert.equal((await evaluate(neighbor, 'kept + 1')).result.result.value, 42)
}
isEnding = true
ask('Browser.close')
assert.equal(await ended, 0)
clearTimeout(limit)
assert.match(log, /crashed: trap: assertion_failed/)
for (const signal of ['SIGSEGV', 'SIGBUS', 'SIGILL', 'SIGTRAP', 'SIGABRT']) {
  const child = spawn(program, ['mcp'], { stdio: ['pipe', 'pipe', 'pipe'] })
  let said = ''
  child.stderr.on('data', (d) => { said += d })
  // Its first answer shows that it is past its start.
  child.stdout.once('data', () => child.kill(signal))
  child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'initialize', params: { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'test', version: '1' } } })}\n`)
  const late = setTimeout(() => child.kill('SIGKILL'), 20_000)
  const how = await new Promise((done) => child.on('close', (code, by) => done(by ?? code)))
  clearTimeout(late)
  assert.equal(how, signal)
  assert.equal(said.split('crashed with signal').length, 2, `it says so once:\n${said.slice(0, 1000)}`)
  assert.match(said, /nosferatab: crashed with signal \d\d at [0-9a-f]{16} from [0-9a-f]{16} for [0-9a-f]{16}\. Please report it/)
}
console.log(`${times} pages crashed, and their neighbor went on`)
process.exit(0)
