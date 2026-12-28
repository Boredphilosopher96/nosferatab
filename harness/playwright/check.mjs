// Runs a plain `npx playwright test` project with Nosferatab and checks what it leaves behind:
//
//   npm ci --prefix harness/playwright && (cd harness/playwright && npx playwright install ffmpeg)
//   node harness/playwright/check.mjs out/nosferatab
//
// With Chromium's path it checks that the project itself is right. The runner sets a locale, takes
// pictures of failures, records videos and keeps traces, all of which scripts that only use the library
// don't ask for.
import { spawnSync } from 'node:child_process'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
import '../runner/lib/paths.mjs'

const HERE = import.meta.dirname
const FLAKY = 'passes on the second try'
const browser = path.resolve(process.argv[2] ?? 'out/nosferatab')
assert(fs.existsSync(browser), `there is no browser at ${browser}`)
fs.rmSync(path.join(HERE, 'out'), { recursive: true, force: true })
const run = spawnSync('npx', ['playwright', 'test'], {
  cwd: HERE, stdio: 'inherit', timeout: 300_000, env: { ...process.env, BROWSER: browser },
})
assert.equal(run.status, 0, 'the tests failed')

const report = JSON.parse(fs.readFileSync(path.join(HERE, 'out', 'report.json'), 'utf8'))
const tests = []
const collect = (suite) => {
  for (const s of suite.specs ?? []) for (const t of s.tests) tests.push({ title: s.title, results: t.results })
  for (const s of suite.suites ?? []) collect(s)
}
report.suites.forEach(collect)
assert.equal(report.stats.unexpected, 0)
assert.equal(report.stats.skipped, 0)
const again = tests.filter((t) => t.results.length > 1).map((t) => t.title)
assert.deepEqual(again, [FLAKY], 'only one test is meant to need a second try')

const [first, second] = tests.find((t) => t.title === FLAKY).results
const file = (result, name) => {
  const a = result.attachments.find((x) => x.name === name)
  assert(a?.path, `the ${name} is missing`)
  return fs.readFileSync(a.path)
}
const picture = file(first, 'screenshot')
assert.deepEqual([picture.readUInt32BE(16), picture.readUInt32BE(20)], [1280, 720], 'the picture has the size of the window')
const video = file(first, 'video')
assert.equal(video.readUInt32BE(0), 0x1a45dfa3, 'the video is a WebM file')
assert(video.length > 2000, `the video has only ${video.length} bytes`)
if (!/chrom/i.test(path.basename(browser))) {
  const [recorded] = tests.find((t) => t.title === 'a recording as proof').results
  assert.equal(file(recorded, 'proof').toString('latin1', 4, 8), 'ftyp', 'the recording is an MP4 file')
}
// The names in a zip archive are plain text.
const trace = file(second, 'trace').toString('latin1')
for (const part of ['.trace', '.network', 'resources/', '.jpeg']) assert(trace.includes(part), `the trace has no ${part}`)
const clients = spawnSync(process.execPath, [path.join(HERE, 'clients.mjs'), browser], { stdio: 'inherit', timeout: 120_000 })
assert.equal(clients.status, 0, 'Puppeteer, Lighthouse or Chrome DevTools MCP failed')
if (!/chrom/i.test(path.basename(browser))) {
  // The program stands in for Chromium, since not every machine has one. The tests see which is meant.
  const again = (command, args) => spawnSync(command, args, { cwd: HERE, encoding: 'utf8', timeout: 120_000, env: { ...process.env, BROWSER: browser } })
  const suite = ['npx', 'playwright', 'test', '-c', 'recheck']
  assert.equal(again(suite[0], suite.slice(1)).status, 1, 'three tests of recheck are meant to fail')
  const told = again(browser, ['recheck', '--chromium', browser, '--', ...suite])
  assert.equal(told.status, 1, told.stderr)
  const [ours, theirs, flaky] = ['Pass in', 'Fail in', '1 of 3 pass'].map((start) => told.stdout.split('\n\n').find((part) => part.startsWith(start)) ?? '')
  assert.match(ours, /only here[^›]*$/, told.stdout)
  assert.match(theirs, /everywhere\n[^›]*$/, told.stdout)
  assert.match(flaky, /once$/, told.stdout)
  const affected = spawnSync(process.execPath, [path.join(HERE, '../../tools/affected/check.mjs'), browser], { stdio: 'inherit', timeout: 180_000 })
  assert.equal(affected.status, 0, 'the reporter for affected tests is wrong')
  const replay = spawnSync(process.execPath, [path.join(HERE, '../../tools/replay/check.mjs'), browser], { stdio: 'inherit', timeout: 180_000 })
  assert.equal(replay.status, 0, 'strict replay is wrong')
}
console.log(`ok: ${tests.length} tests, with a picture, a video and a trace of the one that failed first`)
