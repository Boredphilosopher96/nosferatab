// Checks `nosferatab compile` and what later browsers make of its file, in folders of its own:
//
//   node tools/compiled-test.mjs out/nosferatab
//
// It prints how long a page with a large script takes with and without the file.
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import assert from 'node:assert/strict'

const program = path.resolve(process.argv[2])
const dir = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'nt-compiled-')))
const home = path.join(dir, 'home')
const pack = path.join(home, 'compiled/scripts')
process.on('exit', () => fs.rmSync(dir, { recursive: true, force: true }))

const page = (last) => {
  let s = ''
  for (let i = 0; i < 20_000; i++) s += `function f${i}(a) { const o = { a, i: ${i}, list: [a, ${i}, 'text ${i}'] }; return o.list.map((x) => x + o.i).join() }\n`
  fs.writeFileSync(path.join(dir, 'app.js'), `${s}let n = 0; for (let i = 0; i < 20000; i++) n += globalThis['f' + i](i).length; console.log('sum', n, '${last}')`)
  fs.writeFileSync(path.join(dir, 'page.html'), '<!doctype html><script src="app.js"></script>')
}
const run = (env, args) => {
  const start = performance.now()
  const r = spawnSync(program, args, { cwd: dir, encoding: 'utf8', env: { ...process.env, NOSFERATAB_HOME: home, TMPDIR: dir, ...env } })
  return { ...r, ms: Math.round(performance.now() - start) }
}
const capture = ['capture', 'page.html', '--out', 'out']
const said = () => JSON.stringify(JSON.parse(fs.readFileSync(path.join(dir, 'out/report.json'))))
const opens = (env, last) => {
  const r = run(env, capture)
  assert.equal(r.status, 0, r.stderr)
  assert.match(said(), new RegExp(`sum \\d+ ${last}`))
  return r
}
const refusal = /there are no compiled scripts for this version/
const use = { NOSFERATAB_COMPILED: '1' }

page('one')
const off = { NOSFERATAB_COMPILED: '0' }
const plain = opens(off, 'one')
// The home folder itself can be there: on macOS each start keeps its sandbox rules in it.
const place = path.dirname(pack)
assert(!fs.existsSync(place), 'when told so, it keeps nothing')
// By itself: the first start leaves notes, and the second has another process compile them.
const notes = () => fs.readdirSync(path.join(place, 'notes')).filter((f) => fs.statSync(path.join(place, 'notes', f)).size)
// A start has another process compile what earlier ones noted. That one writes the pack again, so it would mend what is
// damaged here, or write while the folder is removed.
const settle = async (last) => {
  const works = () => spawnSync('ps', ['-axo', 'args'], { encoding: 'utf8' }).stdout.split('\n').some((l) => l.trim().endsWith('compile --notes'))
  while (notes().length || works()) {
    if (notes().length) opens({}, last)
    await new Promise((done) => setTimeout(done, 100))
  }
}
opens({}, 'one')
assert.equal(notes().length, 1)
assert(!fs.existsSync(pack) && !fs.existsSync(path.join(place, 'key')), 'a browser writes notes alone, no bytecode')
opens({}, 'one')
for (let i = 0; i < 300 && !fs.existsSync(pack); i++) await new Promise((done) => setTimeout(done, 100))
// Something else may run beside one of them.
const fastest = (env) => Math.min(...[1, 2, 3].map(() => opens(env, 'one').ms))
assert(fastest({}) < plain.ms * 0.8, 'a later start uses them')
await settle('one')
assert.equal(run({}, ['compile', '--clear']).status, 0)
assert.match(opens(use, 'one').stderr, refusal)
assert.equal(run({}, ['compile', '--clear']).status, 0)
assert(!fs.existsSync(place))

// On macOS the command ends with 1 if it could still connect from its sandbox.
const made = run({}, ['compile', '--', program, ...capture])
assert.equal(made.status, 0, made.stderr)
assert.match(made.stderr, /compiled 1 scripts to \d+ kB/)
assert.equal(fs.statSync(pack).mode & 0o777, 0o600)
assert.deepEqual(fs.readdirSync(path.dirname(pack)).filter((f) => f != 'notes').sort(), ['key', 'scripts'])
assert.deepEqual(fs.readdirSync(dir).filter((f) => f.startsWith('nosferatab-notes')), [], 'the notes are gone')
assert.equal(opens(use, 'one').stderr, '')
const quick = fastest(use)
console.log(`page with ${Math.round(fs.statSync(path.join(dir, 'app.js')).size / 1024)} kB of script: ${plain.ms} ms, compiled ${quick} ms`)

// V8 says nothing when it doesn't take the bytecode, for example since it was made with other settings.
assert(quick < plain.ms * 0.8, 'the bytecode is used')

// Browsers with a login or a profile. One that looks at a damaged file says so, and one that stays out says nothing.
fs.writeFileSync(path.join(dir, 'state.json'), JSON.stringify({ cookies: [{ name: 's', value: 'made-up', domain: '127.0.0.1', path: '/', expires: -1, httpOnly: true, secure: false, sameSite: 'Lax' }], origins: [] }))
const visit = (steps, ...flags) => {
  fs.writeFileSync(path.join(dir, 'steps.json'), JSON.stringify(steps))
  const r = run(use, ['run', 'steps.json', ...flags])
  assert.equal(r.status, 0, r.stdout + r.stderr)
  return r
}
const open = { tool: 'open', args: { url: `file://${dir}/page.html` } }
const whole = fs.readFileSync(pack)
// A script that the file doesn't have yet, so that there is something to note.
page('three')
fs.writeFileSync(pack, 'damaged', { mode: 0o600 })
await settle('three')
fs.writeFileSync(pack, 'damaged', { mode: 0o600 })
for (const flags of [['--state', 'state.json'], ['--profile', 'acme'], ['--secrets', 'acme']]) {
  assert.doesNotMatch(visit([open], ...flags).stderr, refusal, `${flags[0]} takes no kept code`)
  assert.deepEqual(notes(), [], `${flags[0]} keeps nothing`)
}
visit([open, { tool: 'session', args: { file: 'state.json' } }, open])
assert.deepEqual(notes(), [], 'nothing is kept once a login was copied')
assert.match(visit([open]).stderr, refusal)
assert.equal(notes().length, 1, 'without any of them it keeps notes')
await settle('three')
fs.writeFileSync(pack, whole)

// The app changes.
page('two')
assert.equal(opens(use, 'two').stderr, '')
await settle('two')
page('one')

// Damage in the code, in the table, and rights that are too wide.
const good = fs.readFileSync(pack)
const change = (at) => { const b = Buffer.from(good); b[at] ^= 1; fs.writeFileSync(pack, b) }
change(good.length >> 1)
assert.equal(opens(use, 'one').stderr, '')
await settle('one')
change(60)
assert.match(opens(use, 'one').stderr, refusal)
await settle('one')
fs.writeFileSync(pack, good)
fs.chmodSync(pack, 0o644)
assert.match(opens(use, 'one').stderr, refusal)
await settle('one')
fs.writeFileSync(pack, good)
fs.chmodSync(pack, 0o600)
assert.equal(opens(use, 'one').stderr, '')
await settle('one')

// The command's own end, and nothing to compile.
assert.equal(run({}, ['compile', '--', 'sh', '-c', 'exit 7']).status, 7)
assert.equal(run({}, ['compile', '--clear']).status, 0)
assert(!fs.existsSync(path.dirname(pack)))
// A folder that others can open is refused, with what to do about it.
const wide = path.join(dir, 'open')
fs.mkdirSync(wide, { mode: 0o755 })
const refused = spawnSync(program, ['compile', '--', 'true'], { encoding: 'utf8', env: { ...process.env, NOSFERATAB_HOME: wide } })
assert.equal(refused.status, 1)
assert.match(refused.stderr, /chmod 700/)
console.log('ok')
