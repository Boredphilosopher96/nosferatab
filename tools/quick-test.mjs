// Checks that `nosferatab quick` changes when Playwright's workers start and nothing that a test can see:
//
//   node tools/quick-test.mjs out/nosferatab [FOLDER WITH @playwright/test]
//
// The folder is harness/playwright by default. Run npm ci there first.
//
// Runs small suites with and without it and compares what every test came to and saw.
import { spawnSync } from 'node:child_process'
import { createRequire } from 'node:module'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import assert from 'node:assert/strict'

const program = path.resolve(process.argv[2])
const packages = path.resolve(process.argv[3] ?? path.join(import.meta.dirname, '../harness/playwright'))
const dir = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'nt-quick-')))
process.on('exit', () => fs.rmSync(dir, { recursive: true, force: true }))
const cli = createRequire(path.join(packages, 'package.json')).resolve('@playwright/test/cli')
fs.symlinkSync(path.join(packages, 'node_modules'), path.join(dir, 'node_modules'))

const SEES = `import { test, expect } from '@playwright/test'
import fs from 'node:fs'
const see = (name) => fs.appendFileSync(process.env.SEEN, JSON.stringify([name, process.env.TEST_WORKER_INDEX, process.env.TEST_PARALLEL_INDEX, process.env.FROM_CONFIG ?? null, process.env.TZ ?? null,
  process.env.NODE_OPTIONS ?? null, Object.keys(process.env).filter((k) => /QUICK|^PW_TEST_REPORTER$/.test(k)), process.cwd(), process.argv.slice(2), new Date(0).getHours()]) + '\\n')
`
const suites = {
  'set-up project, failures and retries': {
    'playwright.config.js': `import { defineConfig } from '@playwright/test'
process.env.FROM_CONFIG = 'yes'
export default defineConfig({ workers: 3, retries: 1, fullyParallel: true, use: { launchOptions: { executablePath: process.env.BROWSER } },
  projects: [{ name: 'first', testMatch: /set-up/ }, { name: 'app', testMatch: /spec/, dependencies: ['first'] }] })`,
    'set-up.js': `${SEES}test('signs in', () => see('signs in'))`,
    'a.spec.js': `${SEES}for (let i = 0; i < 6; i++) test('page ' + i, async ({ page }, info) => {
  see('page'); await page.setContent('<h1>' + i + '</h1>'); await expect(page.locator('h1')).toHaveText(i === 4 || (i === 2 && !info.retry) ? 'no' : String(i), { timeout: 300 }) })`,
  },
  // Node reads the time zone when it starts, so a worker that is already there can't take it.
  'the configuration sets a time zone': {
    'playwright.config.ts': `import { defineConfig } from '@playwright/test'
process.env.TZ = 'Asia/Tokyo'
const workers: number = 2
export default defineConfig({ workers })`,
    'a.spec.ts': `${SEES}test('one', () => see('one'))`,
    'b.spec.ts': `${SEES}test('two', () => { see('two'); process.exit(3) })`,
  },
}

function run(name, files, quick) {
  const cwd = path.join(dir, `${Object.keys(suites).indexOf(name)}`)
  fs.rmSync(cwd, { recursive: true, force: true })
  fs.mkdirSync(cwd)
  for (const [f, text] of Object.entries(files)) fs.writeFileSync(path.join(cwd, f), text)
  const seen = path.join(cwd, 'seen'), report = path.join(cwd, 'report.json')
  const env = { ...process.env, BROWSER: program, SEEN: seen, PLAYWRIGHT_JSON_OUTPUT_NAME: report, NOSFERATAB_HOME: path.join(dir, 'a "home" of mine'), NODE_OPTIONS: '--no-deprecation' }
  delete env.TZ
  const test = [process.execPath, cli, 'test', '--reporter=json']
  const [command, ...args] = quick ? [program, 'quick', '--', ...test] : test
  const start = performance.now(), r = spawnSync(command, args, { cwd, env, encoding: 'utf8' })
  assert(fs.existsSync(report), `${name}: no report\n${r.stdout}${r.stderr}`)
  const all = []
  const walk = (s) => { for (const x of s.specs ?? []) for (const t of x.tests) all.push([t.projectName, x.title, t.status, t.results.map((o) => [o.status, o.error?.message?.split('\n')[0], o.retry])]); (s.suites ?? []).forEach(walk) }
  JSON.parse(fs.readFileSync(report, 'utf8')).suites.forEach(walk)
  // Which worker takes which test is chance, so compare the lists in order of their text.
  const lines = fs.readFileSync(seen, 'utf8').trim().split('\n').map((l) => { const x = JSON.parse(l); return JSON.stringify([x[0], ...x.slice(3)]) })
  return { ms: Math.round(performance.now() - start), code: r.status, tests: all.map((x) => JSON.stringify(x)).sort(), seen: lines.sort() }
}

for (const [name, files] of Object.entries(suites)) {
  const plain = run(name, files, false), quick = run(name, files, true)
  assert.deepEqual({ ...quick, ms: 0 }, { ...plain, ms: 0 }, name)
  console.log(`${name}: ${plain.tests.length} tests come out the same, ${plain.ms} ms, with quick ${quick.ms}`)
}
const left = spawnSync('pgrep', ['-f', path.join(dir, 'a "home" of mine')], { encoding: 'utf8' }).stdout.trim()
assert.equal(left, '', 'no worker is left over')
