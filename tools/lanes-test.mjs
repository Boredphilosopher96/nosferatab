// Checks that pages in different lanes do their work side by side and that none loses an answer:
//
//   node tools/lanes-test.mjs out/nosferatab [ROUNDS]
//
// Runs once over a socket and once over the pipes that Playwright uses. In each round some contexts
// load pages and count, others crash, and some are closed in the middle of their work.
import { spawn } from 'node:child_process'
import assert from 'node:assert/strict'
import { setTimeout as sleep } from 'node:timers/promises'
import '../harness/runner/lib/paths.mjs'

const [program, rounds = '30'] = process.argv.slice(2)
const limit = setTimeout(() => { console.error('no end after 120 s'); process.exit(1) }, 120_000)

const start = async (piped) => {
  const args = piped ? ['--remote-debugging-pipe'] : ['serve', '--port', '0']
  const child = spawn(program, args, { stdio: ['ignore', 'inherit', 'pipe', 'pipe', 'pipe'] })
  const ended = new Promise((done) => child.on('exit', (code, signal) => done(signal ?? code)))
  const waiting = new Map()
  const receive = (text) => {
    const m = JSON.parse(text)
    if (!m.id) return
    assert(waiting.has(m.id), `a second answer to ${m.id}`)
    waiting.get(m.id)(m)
    waiting.delete(m.id)
  }
  let send
  if (piped) {
    child.stderr.resume()
    let rest = Buffer.alloc(0)
    child.stdio[4].on('data', (d) => {
      rest = Buffer.concat([rest, d])
      for (let end; (end = rest.indexOf(0)) >= 0; rest = rest.subarray(end + 1)) receive(rest.subarray(0, end).toString())
    })
    send = (text) => child.stdio[3].write(`${text}\0`)
  } else {
    const address = await new Promise((done) => {
      let log = ''
      child.stderr.on('data', (d) => {
        log += d
        const m = /listening on (ws:\S+)/.exec(log)
        if (m) done(m[1])
      })
    })
    const socket = new WebSocket(address)
    await new Promise((done, fail) => { socket.onopen = done; socket.onerror = fail })
    socket.onmessage = ({ data }) => receive(data)
    send = (text) => socket.send(text)
  }
  let last = 0
  const ask = (method, params = {}, sessionId) => new Promise((done) => {
    waiting.set(++last, done)
    send(JSON.stringify({ id: last, method, params, sessionId }))
  })
  return { child, ended, ask, waiting }
}

const count = '(() => { let n = 0; for (let i = 0; i < 300000; i++) n += i % 7; return n })()'
const page = `data:text/html,${encodeURIComponent('<ul></ul><script>for (let i = 0; i < 200; i++) document.querySelector("ul").append(document.createElement("li"))</script>')}`

const run = async (piped) => {
  const { child, ended, ask, waiting } = await start(piped)
  const context = async () => (await ask('Target.createBrowserContext')).result.browserContextId
  const open = async (browserContextId) => {
    const { targetId } = (await ask('Target.createTarget', { url: 'about:blank', browserContextId })).result
    return (await ask('Target.attachToTarget', { targetId, flatten: true })).result.sessionId
  }
  const evaluate = async (session, expression) => (await ask('Runtime.evaluate', { expression, returnByValue: true }, session)).result?.result.value

  const kept = await open(await context())
  await evaluate(kept, 'globalThis.kept = 41')
  let work = 0
  const agent = async (who) => {
    for (let round = 0; round < Number(rounds); round++) {
      const id = await context()
      const session = await open(id)
      if (who === 0) {
        assert.equal((await ask('Page.navigate', { url: 'chrome://crash' }, session)).error?.message, 'Target crashed')
      } else if (who === 1) {
        // Every command gets its answer, also those that the end of the context overtakes.
        const left = [ask('Page.navigate', { url: page }, session), ask('Runtime.evaluate', { expression: count }, session)]
        await ask('Target.disposeBrowserContext', { browserContextId: id })
        await Promise.all(left)
        continue
      } else {
        const mark = who * 1000 + round
        await evaluate(session, `globalThis.name = '${mark}'`)
        await ask('Page.navigate', { url: page }, session)
        for (let i = 0; i < 20 && await evaluate(session, 'document.querySelectorAll("li").length') !== 200; i++);
        assert.equal(await evaluate(session, 'document.querySelectorAll("li").length'), 200)
        assert.equal(await evaluate(session, count), 899997)
        work++
      }
      await ask('Target.disposeBrowserContext', { browserContextId: id })
    }
  }
  await Promise.all(Array.from({ length: 12 }, (_, i) => agent(i)))
  assert.equal(await evaluate(kept, 'kept + 1'), 42)
  assert.equal(waiting.size, 0)
  if (piped) child.stdio[3].end()
  else {
    // By then every lane sleeps, and the one that wakes up for this has to answer before it ends.
    await sleep(50)
    const answer = ask('Browser.close')
    assert(await Promise.race([answer, sleep(5000)]), 'no answer to Browser.close')
  }
  assert.equal(await ended, 0)
  console.log(`${piped ? 'pipe' : 'socket'}: ${work} pages beside crashes and early ends`)
}

await run(false)
await run(true)
clearTimeout(limit)
