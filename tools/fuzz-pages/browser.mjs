// One browser process driven over --remote-debugging-pipe, with its memory watched.
import { spawn } from 'node:child_process'
import { readFileSync } from 'node:fs'

export const HANG_MS = Number(process.env.HANG_MS ?? 10_000)
const RSS_LIMIT = Number(process.env.RSS_MB ?? 2048) * 1024 ** 2

export class Browser {
  constructor(exe) {
    this.err = ''
    this.end = null // why it ended: { kind, detail }
    this.next = 1
    this.waiting = new Map()
    this.peak = 0
    const env = { ...process.env, ASAN_OPTIONS: 'detect_leaks=0:abort_on_error=0:symbolize=1' }
    this.child = spawn(exe, ['--remote-debugging-pipe', ...(process.env.CHROMIUM ? ['--headless', '--no-sandbox', '--hide-scrollbars', `--user-data-dir=/tmp/fuzz-chromium-${process.pid}`] : [])], { stdio: ['ignore', 'ignore', 'pipe', 'pipe', 'pipe'], env })
    this.child.stderr.on('data', d => { this.err = (this.err + d).slice(0, 200_000) })
    for (const s of [this.child.stdio[3], this.child.stdio[4]]) s.on('error', () => {})
    let rest = Buffer.alloc(0)
    this.child.stdio[4].on('data', d => {
      rest = Buffer.concat([rest, d])
      for (let at; (at = rest.indexOf(0)) >= 0; rest = rest.subarray(at + 1)) this.receive(JSON.parse(rest.subarray(0, at).toString()))
    })
    this.closed = new Promise(done => this.child.on('close', (code, signal) => {
      clearInterval(this.watch)
      this.end ??= { kind: 'crash', detail: `exit ${code ?? signal}` }
      for (const w of this.waiting.values()) w.fail(new Error('ended'))
      this.waiting.clear()
      done()
    }))
    this.watch = setInterval(() => {
      const rss = this.rss()
      this.peak = Math.max(this.peak, rss)
      if (rss > RSS_LIMIT) this.kill('memory', `${Math.round(rss / 1e6)} MB`)
    }, 50)
  }

  rss() {
    try { return Number(/VmRSS:\s+(\d+)/.exec(readFileSync(`/proc/${this.child.pid}/status`, 'utf8'))?.[1] ?? 0) * 1024 } catch { return 0 }
  }

  kill(kind, detail) {
    this.end ??= { kind, detail }
    this.child.kill('SIGKILL')
  }

  receive(m) {
    if (!m.id) { this.onEvent?.(m); return }
    const w = this.waiting.get(m.id)
    this.waiting.delete(m.id)
    if (m.error) w?.fail(new Error(m.error.message))
    else w?.done(m.result)
  }

  /// Fails when the command is refused or the process ends. No answer in HANG_MS counts as a hang.
  send(method, params = {}, sessionId) {
    if (this.end) return Promise.reject(new Error('ended'))
    const id = this.next++
    return new Promise((done, fail) => {
      const timer = setTimeout(() => this.kill('hang', method), HANG_MS)
      const stop = f => v => { clearTimeout(timer); f(v) }
      this.waiting.set(id, { done: stop(done), fail: stop(fail) })
      this.child.stdio[3].write(JSON.stringify({ id, method, params, sessionId }) + '\0')
    })
  }

  /// A new page in a context of its own.
  async open(width = 800, height = 600) {
    const { browserContextId } = await this.send('Target.createBrowserContext')
    const { targetId } = await this.send('Target.createTarget', { url: 'about:blank', browserContextId, width, height })
    const { sessionId } = await this.send('Target.attachToTarget', { targetId, flatten: true })
    const page = { send: (m, p) => this.send(m, p, sessionId), close: () => this.send('Target.disposeBrowserContext', { browserContextId }) }
    await page.send('Page.enable')
    await page.send('Runtime.enable')
    return page
  }
}
