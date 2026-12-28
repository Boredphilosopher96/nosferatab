// Runs the reporter with a small app and a suite of three tests, changes one thing at a time, and checks what it would skip.
//
//   node tools/affected/check.mjs out/nosferatab      (needs harness/playwright's npm packages)
import assert from 'node:assert/strict'
import { execFileSync, spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

const browser = path.resolve(process.argv[2] ?? 'out/nosferatab'), HERE = import.meta.dirname
const MODULES = path.resolve(HERE, '../../harness/playwright/node_modules')
const root = fs.mkdtempSync(path.join(fs.realpathSync(os.tmpdir()), 'affected-')), app = path.join(root, 'app')
const put = (name, text) => { fs.mkdirSync(path.dirname(path.join(app, name)), { recursive: true }); fs.writeFileSync(path.join(app, name), text) }
const PORT = 20_000 + (process.pid % 20_000)

const FILES = {
  '.gitignore': 'node_modules\ndist\nout\n.env\n',
  'package.json': '{"type":"module"}',
  'index.html': '<!doctype html><link rel=stylesheet href=/style.css><p id=out></p><button id=one>One</button><button id=two>Two</button><script src=/app-HASH.js></script>',
  'src/one.js': "function one() {\n  const inner = () => 'never'\n  return 'one'\n}\n",
  'src/two.js': "async function two() {\n  return (await fetch('/answer')).text()\n}\nfunction early() { return 'early' }\n",
  'src/main.js': "const show = (t) => { document.getElementById('out').textContent = t }\nif (location.search === '?first') sessionStorage.seen = early()\ndocument.getElementById('one').onclick = () => show(one())\ndocument.getElementById('two').onclick = async () => show(await two())\n",
  'style.css': 'p { color: green }',
  'playwright.config.js': `export default {
  testDir: 'suite', outputDir: 'out', workers: 2, timeout: 10000, expect: { timeout: 1500 },
  use: { baseURL: 'http://127.0.0.1:${PORT}', launchOptions: { executablePath: ${JSON.stringify(browser)} } },
  webServer: { command: 'node server.js', url: 'http://127.0.0.1:${PORT}' },
  reporter: [[${JSON.stringify(path.join(HERE, 'reporter.mjs'))}, { program: process.env.PROGRAM, notes: '../notes.json', report: '../report.json' }]],
}\n`,
  'server.js': `import fs from 'node:fs'
import http from 'node:http'
http.createServer((q, r) => {
  if (q.url === '/answer') return r.end(fs.readFileSync('../answer.txt'))
  const at = q.url.split('?')[0], name = 'dist' + (at === '/' ? '/index.html' : at)
  if (!fs.existsSync(name)) { r.statusCode = 404; return r.end() }
  r.setHeader('content-type', { html: 'text/html', js: 'text/javascript', css: 'text/css', map: 'application/json' }[name.split('.').pop()])
  r.end(fs.readFileSync(name))
}).listen(${PORT}, '127.0.0.1')\n`,
  'suite/base.js': `import { test as base } from '@playwright/test'\nimport { watched } from ${JSON.stringify(path.join(HERE, 'affected.mjs'))}\nexport const test = watched(base)\n`,
  'suite/a.spec.js': `import { expect } from '@playwright/test'\nimport { test } from './base.js'
test('one', async ({ page }) => { await page.goto('/'); await page.click('#one'); await expect(page.locator('#out')).toHaveText('one') })
test('two', async ({ page }) => { await page.goto('/'); await page.click('#two'); await expect(page.locator('#out')).toHaveText('two') })
test('a second document', async ({ page }) => { await page.goto('/?first'); await page.goto('/'); await page.reload(); expect(await page.evaluate(() => sessionStorage.seen)).toBe('early') })\n`,
}

const DIGITS = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'
const digits = (n) => { let v = n < 0 ? -n * 2 + 1 : n * 2, s = ''; do { s += DIGITS[(v & 31) | (v > 31 ? 32 : 0)]; v >>= 5 } while (v); return s }
// Joins the sources and names the place of every word, as a real builder's source map does.
function build() {
  const names = ['src/one.js', 'src/two.js', 'src/main.js'], texts = names.map((n) => fs.readFileSync(path.join(app, n), 'utf8'))
  let last = [0, 0, 0]
  const lines = texts.flatMap((t, i) => t.trimEnd().split('\n').map((line, l) => {
    let column = 0
    return [...line.matchAll(/\w+|\S/g)].map((m) => { const s = digits(m.index - column) + digits(i - last[0]) + digits(l - last[1]) + digits(m.index - last[2]); column = m.index; last = [i, l, m.index]; return s }).join(',')
  }))
  const code = texts.map((t) => `${t.trimEnd()}\n`).join(''), name = `app-${Buffer.from(code).toString('base64url').length.toString(16).padStart(8, '0')}`
  fs.rmSync(path.join(app, 'dist'), { recursive: true, force: true })
  put(`dist/${name}.js`, `${code}//# sourceMappingURL=${name}.js.map\n`)
  put(`dist/${name}.js.map`, JSON.stringify({ version: 3, sources: names.map((n) => `../${n}`), sourcesContent: texts, names: [], mappings: lines.join(';') }))
  put('dist/index.html', fs.readFileSync(path.join(app, 'index.html'), 'utf8').replace('app-HASH', name))
  put('dist/style.css', fs.readFileSync(path.join(app, 'style.css'), 'utf8'))
}

let kept
function run(isBuilt = true, program = browser) {
  if (isBuilt) build()
  if (kept) fs.writeFileSync(path.join(root, 'notes.json'), kept)
  fs.rmSync(path.join(root, 'report.json'), { force: true })
  const env = { ...process.env, PROGRAM: program, NOSFERATAB_HOME: path.join(root, 'home'), NODE_OPTIONS: '' }
  const r = spawnSync(process.execPath, [path.join(MODULES, '@playwright/test/cli.js'), 'test'], { cwd: app, env, encoding: 'utf8', timeout: 60_000 })
  const file = path.join(root, 'report.json')
  return { text: r.stdout + r.stderr, rows: fs.existsSync(file) ? JSON.parse(fs.readFileSync(file, 'utf8')) : [] }
}

try {
  for (const [n, t] of Object.entries(FILES)) put(n, t)
  fs.writeFileSync(path.join(root, 'answer.txt'), 'two')
  fs.symlinkSync(MODULES, path.join(app, 'node_modules'))
  execFileSync('git', ['init', '-q'], { cwd: app })
  const first = run()
  assert.deepEqual(first.rows.map((r) => [r.outcome, r.skip, r.problems]), Array(3).fill(['expected', false, []]), first.text)
  kept = fs.readFileSync(path.join(root, 'notes.json'))

  const ALL = ['one', 'two', 'a second document']
  const expect = (what, picked, edits, isBuilt) => {
    const was = Object.keys(edits).map((n) => [n, FILES[n]])
    for (const [n, t] of Object.entries(edits)) put(n, t(FILES[n]))
    const r = run(isBuilt)
    for (const [n, t] of was) if (t === undefined) fs.rmSync(path.join(app, n)); else put(n, t)
    assert.deepEqual(r.rows.filter((x) => !x.skip).map((x) => x.title), picked, `${what}:\n${r.text}`)
    assert(!r.text.includes('ALARM'), `${what}:\n${r.text}`)
    return r
  }
  expect('nothing changed', [], {})
  const { rows } = expect('a function that one test runs', ['one'], { 'src/one.js': (t) => t.replace("'one'", "'other'") })
  assert.equal(rows[0].outcome, 'unexpected')
  expect('a function that nobody runs', [], { 'src/one.js': (t) => t.replace("'never'", "'not once'") })
  expect('a function that only ran in an earlier document', ['a second document'], { 'src/two.js': (t) => t.replace("'early'", "'soon'") })
  expect('code outside of functions', ALL, { 'src/two.js': (t) => `${t}var x = 1\n` })
  expect('a style', ALL, { 'style.css': (t) => t.replace('green', 'blue') })
  expect('the page', ALL, { 'index.html': (t) => t.replace('One', 'First') })
  expect('the server', ALL, { 'server.js': (t) => `${t}// changed\n` })
  expect('a new file', ALL, { 'src/new.js': () => 'var a\n' })
  expect('settings that git ignores', ALL, { 'src/.env': () => 'A=1\n' })
  expect('an edit that was not built', ALL, { 'src/one.js': (t) => t.replace("'one'", "'other'") }, false)

  // What the reporter can't see is an alarm.
  fs.writeFileSync(path.join(root, 'answer.txt'), 'three')
  const wrong = run()
  assert.match(wrong.text, /ALARM: ".*two" failed, but would have been skipped/)
  fs.writeFileSync(path.join(root, 'answer.txt'), 'two')
  assert.match(run(true, '/bin/false').text, /nothing can be said about this run/)
  console.log('ok: affected tests, 11 cases and an alarm')
} finally { fs.rmSync(root, { recursive: true, force: true }) }
