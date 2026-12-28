// Says which tests of a run could have been skipped. It only watches: every test runs, and one that fails although it would have
// been skipped is an alarm. docs/affected-tests.md tells how to use it and why this is right.
//
//   reporter: [['list'], ['./affected/reporter.mjs', { program: '/path/to/nosferatab' }]]
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import { createRequire } from 'node:module'
import os from 'node:os'
import path from 'node:path'
import { hash, linkUnits, readFolder, readServer, readUnits, unitsThatRan } from './looks.mjs'

const VERSION = 1
const COMMON = { setup: 'the browser or its settings', files: 'other files', build: 'the build', pages: 'scripts without a source map', styles: 'styles', top: 'code outside of functions' }

export default class Affected {
  constructor(options = {}) {
    this.options = options
    this.dir = process.env.NOSFERATAB_AFFECTED_DIR = fs.mkdtempSync(path.join(os.tmpdir(), 'nosferatab-affected-'))
    this.ends = new Map()
  }

  printsToStdio() { return false }

  onBegin(config, suite) {
    try {
      this.config = config
      this.tests = suite.allTests()
      this.projects = new Map(config.projects.map((p) => [p.name, p]))
      const from = path.dirname(config.configFile ?? path.join(config.rootDir, 'x'))
      this.root = path.resolve(from, this.options.root ?? '.')
      this.store = path.resolve(from, this.options.notes ?? 'node_modules/.cache/nosferatab/affected.json')
      this.leaveOut = [this.store, ...config.projects.map((p) => p.outputDir), ...(this.options.leaveOut ?? []).map((d) => path.resolve(from, d))]
      this.parse = readParser(config.configFile ?? import.meta.filename)
      this.old = readNotes(this.store)
      this.files = readFolder(this.root, this.leaveOut)
      this.program = this.options.program ?? process.env.NOSFERATAB ?? 'nosferatab'
    } catch (e) { this.broken = e }
  }

  // The first moment when the server of the tests is surely there.
  onTestBegin() {
    if (this.broken || this.now) return
    this.now = this.look()
    this.now.catch(() => {})
  }

  onTestEnd(test, result) { this.ends.set(test.id, { result, ms: (this.ends.get(test.id)?.ms ?? 0) + result.duration }) }

  // Everything that can be known before a test runs.
  async look() {
    const uses = [...this.projects.values()].map((p) => p.use)
    const starts = new Set([...uses.map((u) => u.baseURL), ...(this.options.pages ?? [])].filter(Boolean).map((u) => new URL(u).href))
    if (!starts.size) throw new Error('the Playwright config has no baseURL')
    const own = [...starts].map((s) => new URL(s).origin)
    for (const t of Object.values(this.old.tests)) for (const u of Object.keys(t.pages ?? {})) if (own.includes(new URL(u).origin)) starts.add(u)
    const build = this.options.build && path.resolve(path.dirname(this.config.configFile), this.options.build)
    const seeds = build ? fs.readdirSync(build, { recursive: true }).filter((n) => /\.(m?js|css)$/.test(n)).map((n) => `/${n.replaceAll(path.sep, '/')}`) : []
    const server = await readServer([...starts], seeds, uses.some((u) => u.ignoreHTTPSErrors))
    return { server, ...this.readApp(server) }
  }

  readApp(server) {
    const byPrint = new Map(), units = new Map(), linked = new Map(), stale = new Set(), generated = new Map(), app = new Set()
    for (const [n, h] of this.files) byPrint.set(h, [...(byPrint.get(h) ?? []), n])
    const bases = new Map(), libraries = new Set()
    for (const n of this.files.keys()) bases.set(path.posix.basename(n), [...(bases.get(path.posix.basename(n)) ?? []), n])
    for (const [url, s] of server.scripts) {
      if (!s.map) continue
      const places = s.map.sources.map((name, i) => {
        const clean = String(name).split('?')[0], base = path.posix.basename(clean), text = s.map.sourcesContent[i]
        if (/(^|\/)node_modules\//.test(clean)) { libraries.add(hash(text)); return null }
        const same = (byPrint.get(hash(text)) ?? []).filter((n) => path.posix.basename(n) === base)
        if (same.length) { for (const n of same) { app.add(n); if (!units.has(n)) units.set(n, readUnits(n, text, this.parse)) } return same }
        const folder = path.posix.basename(path.posix.dirname(clean))
        if ((bases.get(base) ?? []).some((n) => folder === '..' || folder === '.' || path.posix.basename(path.posix.dirname(n)) === folder || !n.includes('/'))) stale.add(base)
        else generated.set(clean, hash(text))
        return null
      })
      linked.set(url, { places, ...linkUnits(s.text, s.map, (i) => places[i] && units.get(places[i][0])) })
    }
    generated.set('node_modules', hash([...libraries].sort().join()))
    const specs = new Set(this.tests.map((t) => this.nameOf(t.location.file)))
    const shared = this.usedElsewhere(app, specs)
    const other = {}, top = Object.fromEntries(generated), plain = {}, styles = {}
    for (const [n, h] of this.files) if (!specs.has(n) && (!app.has(n) || shared.has(n))) other[n] = h
    for (const [n, u] of units) top[n] = u[0].print
    for (const [u, s] of server.scripts) if (!s.map) plain[hash(s.text)] = new URL(u).pathname
    for (const [u, h] of server.styles) styles[h] = new URL(u).pathname
    // A unit that no source map mentions may have been worked into any script.
    const mentioned = new Set()
    for (const { places, found } of linked.values()) places.forEach((p, i) => { if (p) for (const k of found[i]) for (const n of p) mentioned.add(`${n}#${units.get(n)[k].key}`) })
    const lost = [...units].flatMap(([n, us]) => us.slice(1).map((u) => `${n}#${u.key}`).filter((x) => !mentioned.has(x)))
    const parts = { files: other, build: Object.fromEntries([...stale].map((n) => [n, 'older than the file'])), pages: plain, styles, top }
    return { units, linked, stale, lost, parts, byHash: new Set([...server.scripts.values()].map((s) => s.print)) }
  }

  // Sources that something else than the app reads as well, such as a server or a helper of the tests, and what those import.
  usedElsewhere(app, specs) {
    const keyOf = (n) => { const p = path.posix.parse(n); return p.name === 'index' ? path.posix.basename(p.dir) : p.name }
    const importsOf = (n) => [...fs.readFileSync(path.join(this.root, n), 'utf8').matchAll(/\b(?:from|import|require)\b\s*\(?\s*["'`]([^"'`]+)["'`]/g)].map((m) => path.posix.basename(m[1]).replace(/\.(?:[mc]?[jt]sx?|json|vue|svelte)$/, ''))
    const byKey = new Map()
    for (const n of app) byKey.set(keyOf(n), [...(byKey.get(keyOf(n)) ?? []), n])
    const shared = new Set(), queue = [...this.files.keys()].filter((n) => /\.(?:[mc]?[jt]sx?|vue|svelte)$/.test(n) && !app.has(n) && (specs.has(n) || !/\.(?:test|spec|stories|cy)\.\w+$/.test(n)))
    while (queue.length) for (const key of importsOf(queue.pop())) for (const n of byKey.get(key) ?? []) if (!shared.has(n)) { shared.add(n); queue.push(n) }
    return shared
  }

  nameOf(file) { return path.relative(this.root, file).replaceAll(path.sep, '/') }

  setupOf(project) {
    const file = project.use.launchOptions?.executablePath, s = file && fs.statSync(file, { throwIfNoEntry: false })
    // With a sign-in before it, that test's looks stand for the file.
    const state = typeof project.use.storageState === 'string' && !project.dependencies.length ? path.resolve(this.root, project.use.storageState) : ''
    const kept = state && fs.existsSync(state) ? hash(fs.readFileSync(state)) : ''
    return hash(JSON.stringify([VERSION, this.nameOf(this.config.configFile ?? this.root), project.name, project.use, kept, s && [s.size, s.mtimeMs], this.config.version, process.version, process.platform, this.options.version ?? '']))
  }

  // Under each name what is there now. A name that isn't in it is gone.
  printsNow(now) {
    const prints = new Map([...this.projects.values()].map((p) => [`setup ${p.name}`, this.setupOf(p)]))
    for (const [k, part] of Object.entries(now.parts)) prints.set(k, hash(JSON.stringify(Object.entries(part).sort(([a], [b]) => (a < b ? -1 : 1)))))
    for (const t of this.tests) { const n = this.nameOf(t.location.file); prints.set(`spec ${n}`, this.files.get(n) ?? '') }
    for (const [u, h] of Object.entries(now.server.pages)) prints.set(`page ${u}`, h)
    for (const [n, us] of now.units) for (const u of us) prints.set(`${n}#${u.key}`, u.print)
    return prints
  }

  async onEnd() {
    try {
      if (this.broken) throw this.broken
      if (!this.now) return
      const now = await this.now, prints = this.printsNow(now)
      const answers = this.decide(now, prints)
      const made = this.note(now, prints)
      this.save(now, made)
      this.tell(now, answers, made)
    } catch (e) {
      console.log(`\nAffected tests: nothing can be said about this run, ${e.message}`)
    } finally { fs.rmSync(this.dir, { recursive: true, force: true }) }
  }

  decide(now, prints) {
    const runs = this.tests.map((t) => {
      const o = this.old.tests[t.id]
      return { name: t.id, passed: o?.passed ?? true, is_whole: !!o && !o.problems.length, looks: Object.entries(o?.looks ?? {}).map(([name, print]) => ({ name, print })) }
    })
    const asked = new Set(runs.flatMap((r) => r.looks.map((l) => l.name)))
    // A build that is older than its sources says nothing about either.
    const question = { runs, now: now.stale.size ? [] : [...asked].map((name) => ({ name, print: prints.get(name) ?? '' })) }
    const r = spawnSync(this.program, ['affected', '-'], { input: JSON.stringify(question), maxBuffer: 1 << 28, encoding: 'utf8' })
    if (r.error || r.status !== 0) throw new Error(`${this.program} affected failed: ${r.error?.message ?? r.stderr.trim()}`)
    return new Map(JSON.parse(r.stdout).map((a) => [a.name, a]))
  }

  // The looks of this run, by test.
  note(now, prints) {
    const made = {}
    let changed = ''
    const after = readFolder(this.root, this.leaveOut)
    for (const n of new Set([...after.keys(), ...this.files.keys()])) if (after.get(n) !== this.files.get(n)) changed ||= n
    for (const t of this.tests) {
      const end = this.ends.get(t.id)
      if (!end || end.result.status === 'skipped' || end.result.status === 'interrupted') continue
      const problems = [], looks = {}, project = t.parent.project()
      const n = { title: t.titlePath().slice(1).filter(Boolean).join(' › '), passed: end.result.status === 'passed' && end.result.retry === 0, ms: end.ms, problems, looks, pages: {} }
      made[t.id] = n
      if (changed) problems.push(`${changed} changed while the tests ran`)
      if (now.stale.size) problems.push(`the build is older than ${[...now.stale][0]}`)
      if (this.config.globalSetup) problems.push('globalSetup, which nobody watches')
      const file = path.join(this.dir, `${t.id}-${end.result.retry}-${t.repeatEachIndex}.json`)
      if (!fs.existsSync(file)) { problems.push('it uses no watched page'); continue }
      const saw = JSON.parse(fs.readFileSync(file, 'utf8'))
      problems.push(...saw.problems)
      n.pages = saw.pages
      const worker = path.join(this.dir, `worker-${saw.worker}.json`), later = fs.existsSync(worker) ? JSON.parse(fs.readFileSync(worker, 'utf8')) : {}
      for (const k of [`setup ${project.name}`, `spec ${this.nameOf(t.location.file)}`, ...Object.keys(now.parts), ...now.lost]) looks[k] = prints.get(k)
      for (const [u, h] of Object.entries(saw.pages)) looks[`page ${u}`] = h
      for (const u of saw.styles) if (!now.server.styles.has(u)) problems.push(`the style sheet ${u}, which no page or script names`)
      const add = (places) => (source, k) => { for (const name of places[source]) { const u = now.units.get(name)[k]; looks[`${name}#${u.key}`] = u.print } }
      const known = new Set()
      for (const s of saw.scripts) {
        if (saw.pages[s.url] !== undefined) continue
        known.add(s.url)
        const is = now.server.scripts.get(s.url)
        if (!is || is.print !== later[s.url] || is.text.length !== s.functions.reduce((n, f) => Math.max(n, f[1]), 0)) { problems.push(`the script ${s.url}, which ${is ? 'changed while the tests ran' : 'no page or script names'}`); continue }
        const l = now.linked.get(s.url)
        if (l) unitsThatRan(l, s.functions, (i) => now.units.get(l.places[i][0]), add(l.places))
      }
      // Loaded, but not by the page itself: a worker's, for example. Nothing says what ran there.
      for (const u of saw.requested) {
        if (known.has(u)) continue
        const l = now.linked.get(u)
        if (!now.server.scripts.has(u)) problems.push(`the script ${u}, which no page or script names`)
        else if (l) l.places.forEach((p, i) => p && now.units.get(p[0]).forEach((_, k) => add(l.places)(i, k)))
      }
    }
    this.join(made)
    return made
  }

  // A test also looks at what the tests before it looked at, if it starts from what they left: a shared sign-in, or a serial group.
  join(made) {
    const own = new Map(Object.entries(made).map(([id, n]) => [id, { looks: { ...n.looks }, problems: [...n.problems], pages: n.pages, passed: n.passed }]))
    const before = (name, seen = new Set()) => { for (const d of this.projects.get(name)?.dependencies ?? []) if (!seen.has(d)) { seen.add(d); before(d, seen) } return seen }
    const serial = (t) => { let top = null; for (let s = t.parent; s; s = s.parent) if (s._parallelMode === 'serial') top = s; return top }
    for (const t of this.tests) {
      const n = made[t.id], names = before(t.parent.project().name), group = serial(t)
      if (!n) continue
      for (const o of this.tests) {
        if (o === t || !(names.has(o.parent.project().name) || (group && serial(o) === group))) continue
        const from = own.get(o.id)
        if (!from) { if (o.expectedStatus !== 'skipped') n.problems.push(`"${o.title}" before it, which didn't run`); continue }
        Object.assign(n.looks, from.looks)
        if (from.problems.length || !from.passed) n.problems.push(`"${o.title}" before it: ${from.problems[0] ?? 'it failed'}`)
        n.pages = { ...from.pages, ...n.pages }
      }
    }
  }

  save(now, made) {
    fs.mkdirSync(path.dirname(this.store), { recursive: true })
    const at = `${this.store}.${process.pid}`
    fs.writeFileSync(at, JSON.stringify({ version: VERSION, parts: now.parts, tests: { ...this.old.tests, ...made } }), { mode: 0o600 })
    fs.renameSync(at, this.store)
  }

  why(now, a) {
    const o = this.old.tests[a.name]
    if (!o) return 'it has no notes yet'
    if (a.because === 'failed') return 'it failed or needed a second try'
    if (a.because === 'notes') return `it can't be followed: ${o.problems[0]}`
    if (now.stale.size) return `the build is older than ${[...now.stale][0]}`
    const [kind] = a.because.split(' '), part = now.parts[a.because]
    if (part) {
      const was = this.old.parts?.[a.because] ?? {}
      const names = [...new Set([...Object.keys(part), ...Object.keys(was)])].filter((n) => part[n] !== was[n])
      const shown = a.because === 'pages' || a.because === 'styles' ? names.map((n) => part[n] ?? was[n]) : names
      return `${COMMON[a.because]} changed${shown.length ? `: ${shown[0]}${shown.length > 1 ? ` and ${shown.length - 1} more` : ''}` : ''}`
    }
    if (kind === 'setup') return `${COMMON.setup} changed`
    if (kind === 'spec' || kind === 'page') return `${a.because.slice(5)} changed`
    const at = a.because.lastIndexOf('#'), name = a.because.slice(0, at), u = now.units.get(name)?.find((x) => x.key === a.because.slice(at + 1))
    return u ? `the function at ${name}:${u.line} changed` : `a function of ${name} is gone`
  }

  tell(now, answers, made) {
    const ran = this.tests.filter((t) => this.ends.has(t.id)), of = (t) => answers.get(t.id)
    const skipped = ran.filter((t) => of(t).skip), ms = (list) => list.reduce((n, t) => n + this.ends.get(t.id).ms, 0)
    const wrong = skipped.filter((t) => t.outcome() === 'unexpected' || t.outcome() === 'flaky')
    const seconds = (n) => `${(n / 1000).toFixed(1)} s`
    console.log(`\nAffected tests, only watching: ${skipped.length} of ${ran.length} tests would have been skipped, ${seconds(ms(skipped))} of ${seconds(ms(ran))}.`)
    const reasons = new Map()
    for (const t of ran) if (!of(t).skip) { const w = this.why(now, of(t)); reasons.set(w, (reasons.get(w) ?? 0) + 1) }
    const list = [...reasons].sort((a, b) => b[1] - a[1])
    for (const [w, n] of list.slice(0, 8)) console.log(`  ${n} would run: ${w}`)
    if (list.length > 8) console.log(`  and ${list.length - 8} more reasons`)
    for (const t of wrong) console.log(`  ALARM: "${made[t.id]?.title ?? t.title}" failed, but would have been skipped. Something it depends on isn't noted.`)
    if (this.options.report) {
      fs.writeFileSync(path.resolve(path.dirname(this.config.configFile), this.options.report), JSON.stringify(ran.map((t) => ({ title: t.title, project: t.parent.project().name, outcome: t.outcome(), skip: of(t).skip, why: of(t).skip ? '' : this.why(now, of(t)), problems: made[t.id]?.problems ?? [] })), null, 1))
    }
  }
}

function readNotes(file) {
  try {
    const n = JSON.parse(fs.readFileSync(file, 'utf8'))
    if (n.version === VERSION && n.tests) return n
  } catch { /* No notes, or a file that was cut off: every test runs. */ }
  return { tests: {} }
}

// Playwright brings a parser along. Without one each source counts as a whole.
function readParser(from) {
  const require = createRequire(from)
  for (const name of ['@playwright/test/package.json', 'playwright/package.json']) {
    try {
      const { babelParse } = createRequire(require.resolve(name))('playwright/lib/transform/babelBundle')
      return (text, file) => babelParse(text, file, true)
    } catch { /* The next one. */ }
  }
  return () => { throw new Error('no parser') }
}
