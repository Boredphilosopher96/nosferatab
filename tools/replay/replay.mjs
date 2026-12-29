// Records what the server answered in each test, and runs the test again without asking the server. docs/strict-replay.md tells
// how to use it and why a request that isn't exactly on the recording fails.
//
//   import { test as base } from '@playwright/test'
//   import { replayed } from './replay/replay.mjs'
//   export const test = replayed(base)
//
// NOSFERATAB_REPLAY=record makes new recordings, =off asks the server for everything. Otherwise tests with a recording use it.
import crypto from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'

const JWT = /eyJ[\w-]{10,}\.[\w-]{10,}\.[\w-]*/

export function replayed(base, { dir = 'recordings', headers = [] } = {}) {
  const mode = process.env.NOSFERATAB_REPLAY ?? ''
  if (!['', 'record', 'off'].includes(mode)) throw new Error('NOSFERATAB_REPLAY is record, off or not set')
  if (mode === 'off') return base
  return base.extend({
    page: async ({ page }, use, info) => {
      const file = fileOf(info, dir), isKept = fs.existsSync(file)
      if (!isKept && mode !== 'record') return use(page)
      const session = await page.context().newCDPSession(page), problems = []
      const send = (method, params) => session.send(`Nosferatab.${method}`, params).catch((e) => { throw new Error(`${e.message}. Recordings need Nosferatab as the browser`) })
      page.context().on('serviceworker', () => problems.push('a service worker'))
      const watch = (p) => p.on('websocket', (s) => problems.push(`a web socket, ${new URL(s.url()).pathname}`))
      watch(page)
      page.context().on('page', watch)
      if (mode === 'record') await send('record', { headers })
      else await send('replay', { recording: fs.readFileSync(file, 'utf8') })
      await use(page)
      if (mode === 'record' && page.isClosed()) problems.push('the test closes its page')
      const report = mode === 'record' && page.isClosed() ? { problems: [], left_out: [], recording: { shots: [] } } : await send('endRecording')
      if (mode !== 'record') {
        if (report.missed.length) throw new Error(`These requests aren't on the recording ${path.relative(process.cwd(), file)}:\n  ${report.missed.join('\n  ')}\nIf the app is meant to ask this, record again with NOSFERATAB_REPLAY=record`)
        return
      }
      problems.push(...report.problems)
      const text = `${JSON.stringify({ ...report.recording, shots: report.recording.shots.toSorted(order) }, null, 1)}\n`
      if (JWT.test(text)) problems.push('an answer that looks like a token')
      if (info.status !== info.expectedStatus) problems.push('the test failed')
      if (problems.length) {
        // The recording from before belongs to another version of the test.
        fs.rmSync(file, { force: true })
        info.annotations.push({ type: 'not recorded', description: problems.join('; ') })
        console.log(`"${info.title}" isn't recorded and keeps asking the server: ${problems.join('; ')}`)
        return
      }
      if (report.left_out.length) info.annotations.push({ type: 'headers left out', description: report.left_out.join(', ') })
      fs.mkdirSync(path.dirname(file), { recursive: true })
      fs.writeFileSync(file, text)
    },
  })
}

// The same run gives the same file, whatever order the answers came in.
const order = (a, b) => { const [x, y] = [a, b].map((s) => JSON.stringify([String(s.question.writes).padStart(6, '0'), s.question])); return x < y ? -1 : x > y ? 1 : 0 }

function fileOf(info, dir) {
  const title = info.titlePath.slice(1).join(' '), whole = `${info.project.name}\n${path.basename(info.file)}\n${title}`
  const name = title.toLowerCase().replace(/[^a-z0-9]+/g, '-').slice(0, 60)
  return path.join(info.config.configFile ? path.dirname(info.config.configFile) : info.config.rootDir, dir, path.basename(info.file).replace(/\.\w+$/, ''), `${name}-${crypto.createHash('sha256').update(whole).digest('hex').slice(0, 8)}.json`)
}
