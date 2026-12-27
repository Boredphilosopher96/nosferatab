// Loaded into Playwright's processes with NODE_OPTIONS=--require. Notes what each one waits for, without
// changing what it does: how long the event loop was idle before each message of the browser, how long each
// command took, and when browsers started and ended. Writes one file for each process to $LOOP_WATCH.
const fs = require('node:fs')
const path = require('node:path')
const child = require('node:child_process')

const dir = process.env.LOOP_WATCH
if (dir) {
  const now = () => performance.timeOrigin + performance.now()
  const idle = () => performance.eventLoopUtilization().idle
  const began = now(), waits = [], methods = {}, browsers = []
  let last = 0
  // Whoever ends a wait is what was waited for.
  const woke = (what) => {
    const t = idle(), length = t - last
    last = t
    if (length > 0.02) waits.push([now(), length, what])
  }
  const spawn = child.spawn
  child.spawn = function (file, ...rest) {
    const at = now()
    const p = spawn.call(this, file, ...rest)
    if (file !== process.env.BROWSER || !p.stdio[4]) return p
    const open = new Map(), born = { at, first: 0, ended: 0, pid: p.pid }
    browsers.push(born)
    const write = p.stdio[3].write
    p.stdio[3].write = function (d, ...more) {
      const s = typeof d === 'string' ? d : d.subarray(0, 4000).toString('latin1')
      const m = /^\{"id":(\d+),"method":"([\w.]+)"/.exec(s) ?? /^\{"method":"([\w.]+)".*?"id":(\d+)/.exec(s)?.toSpliced(1, 2, ...[2, 1].map((i) => /^\{"method":"([\w.]+)".*?"id":(\d+)/.exec(s)[i]))
      if (m) open.set(m[1], [now(), m[2]])
      return write.call(this, d, ...more)
    }
    const emit = p.stdio[4].emit
    let isStart = true
    p.stdio[4].emit = function (name, d, ...more) {
      if (name === 'data') {
        born.first ||= now()
        const t = now(), s = d.toString('latin1'), answered = []
        for (let i = isStart ? 0 : s.indexOf('\0') + 1; i < s.length && (i > 0 || isStart); i = s.indexOf('\0', i) + 1) {
          const m = s.startsWith('{"id":', i) && /\d+/.exec(s.slice(i + 6, i + 20))
          const sent = m && open.get(m[0])
          if (sent) {
            open.delete(m[0])
            const o = (methods[sent[1]] ??= { count: 0, ms: 0, most: 0 }), ms = t - sent[0]
            o.count++
            o.ms += ms
            o.most = Math.max(o.most, ms)
            answered.push(sent[1])
          }
          if (s.indexOf('\0', i) < 0) break
        }
        isStart = s.endsWith('\0')
        woke(answered[0] ?? 'event')
      }
      return emit.call(this, name, d, ...more)
    }
    p.on('exit', () => { woke('exit'); born.ended = now() })
    return p
  }
  process.on('exit', () => {
    const u = process.cpuUsage()
    fs.writeFileSync(path.join(dir, `${process.pid}.json`), JSON.stringify({ argv: process.argv.slice(1), began, ended: now(), cpuMs: (u.user + u.system) / 1000, idleMs: idle(), waits, methods, browsers }))
  })
}
