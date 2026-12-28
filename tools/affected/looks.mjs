// What there is to look at: the files of the folder, what the server hands out, and the functions in the sources.
import { execFileSync } from 'node:child_process'
import crypto from 'node:crypto'
import fs from 'node:fs'
import http from 'node:http'
import https from 'node:https'
import path from 'node:path'
import zlib from 'node:zlib'

export const hash = (x) => crypto.createHash('sha256').update(x).digest('hex').slice(0, 32)

// Builders put a hash of the content into a file's name. What is in those files is looked at by itself.
const nameless = (text) => text.replace(/([-.])[\w-]{8,}(\.(?:js|mjs|css)\b)/g, '$1*$2')
export const pagePrint = (status, text) => hash(`${status}\n${nameless(text)}`)

// Every file that git knows or would offer to add, and the settings files that it is often told to ignore.
export function readFolder(root, leaveOut) {
  const names = new Set(execFileSync('git', ['ls-files', '-z', '-co', '--exclude-standard'], { cwd: root, maxBuffer: 1 << 28 }).toString().split('\0').filter(Boolean))
  for (const n of execFileSync('git', ['ls-files', '-z', '-oi', '--exclude-standard', '--', '.env*', '**/.env*', ':!**/node_modules/**'], { cwd: root, maxBuffer: 1 << 28 }).toString().split('\0')) if (n) names.add(n)
  const files = new Map()
  for (const n of [...names].sort()) {
    const full = path.join(root, n)
    if (leaveOut.some((d) => full === d || full.startsWith(d + path.sep))) continue
    const s = fs.lstatSync(full, { throwIfNoEntry: false })
    if (!s) continue
    files.set(n, s.isSymbolicLink() ? `link ${fs.readlinkSync(full)}` : s.isFile() ? hash(fs.readFileSync(full)) : hash(JSON.stringify([...readFolder(full, leaveOut)])))
  }
  return files
}

const LARGEST = 64 << 20
export function get(url, isInsecure) {
  return new Promise((done, fail) => {
    const q = (url.startsWith('https:') ? https : http).get(url, { rejectUnauthorized: !isInsecure, timeout: 15_000, headers: { accept: '*/*', 'accept-encoding': 'gzip, br' } }, (r) => {
      const unpack = { gzip: zlib.createGunzip, br: zlib.createBrotliDecompress }[r.headers['content-encoding']]
      const parts = []
      let size = 0
      const body = unpack ? r.pipe(unpack()) : r
      r.on('error', fail)
      body.on('error', fail)
      body.on('data', (d) => { size += d.length; if (size > LARGEST) q.destroy(new Error(`${url} is too large`)); else parts.push(d) })
      body.on('end', () => done({ status: r.statusCode, type: r.headers['content-type'] ?? '', to: r.headers.location ?? '', map: r.headers.sourcemap, text: Buffer.concat(parts).toString('utf8') }))
    })
    q.on('timeout', () => q.destroy(new Error(`${url} doesn't answer`)))
    q.on('error', fail)
  })
}

const MOST_FILES = 5000
const NAMED = /["'`(=]([^"'`()\s<>=]+\.(?:m?js|cjs|jsx|tsx?|vue|svelte|css)(?:\?[^"'`()\s<>]*)?)["'`)\s>]/g

// Follows the names of scripts and styles from the pages on, as far as they are on the same server.
// `seeds` are names that the scripts put together, so that no reader finds them.
export async function readServer(pages, seeds, isInsecure) {
  const out = { pages: {}, scripts: new Map(), styles: new Map() }
  const asked = new Set()
  let queue = []
  const want = (name, from) => {
    if (name.includes('${') || name.startsWith('data:')) return
    for (const start of [from, new URL('/', from).href]) {
      if (!URL.canParse(name, start)) continue
      const u = new URL(name, start)
      u.hash = ''
      if (u.origin === new URL(from).origin && !asked.has(u.href)) { asked.add(u.href); queue.push(u.href) }
    }
  }
  const take = (text, from) => { for (const m of text.matchAll(NAMED)) want(m[1], from) }
  await Promise.all(pages.map(async (url) => {
    const r = await get(url, isInsecure)
    const isMoved = r.status >= 300 && r.status < 400
    out.pages[url] = pagePrint(r.status, isMoved ? r.to : r.text)
    if (!isMoved) take(r.text, url)
    for (const s of seeds) want(s, url)
  }))
  while (queue.length) {
    if (asked.size > MOST_FILES) throw new Error(`the app has more than ${MOST_FILES} scripts and styles`)
    const now = queue.splice(0, 16)
    await Promise.all(now.map(async (url) => {
      const r = await get(url, isInsecure)
      if (r.status !== 200) return
      // A server that answers every unknown path with the app's page says so in the type.
      if (/css/.test(r.type)) { out.styles.set(url, hash(r.text)); take(r.text, url); return }
      if (!/javascript|ecmascript/.test(r.type)) return
      out.scripts.set(url, { print: hash(r.text), text: r.text, map: await readMap(url, r, isInsecure) })
      take(r.text, url)
    }))
  }
  return out
}

async function readMap(url, r, isInsecure) {
  const name = r.map ?? [...r.text.matchAll(/^\/\/[#@] ?sourceMappingURL=(\S+)\s*$/gm)].at(-1)?.[1]
  if (!name) return null
  try {
    const inline = /^data:[^,]*?(;base64)?,(.*)$/s.exec(name)
    const text = inline ? (inline[1] ? Buffer.from(inline[2], 'base64').toString('utf8') : decodeURIComponent(inline[2])) : (await get(new URL(name, url).href, isInsecure)).text
    const map = JSON.parse(text)
    // Without the sources nothing says which version of them was built.
    return Array.isArray(map.sources) && typeof map.mappings === 'string' && map.sourcesContent?.length === map.sources.length && map.sourcesContent.every((s) => typeof s === 'string') ? map : null
  } catch { return null }
}

const CODE = new Uint8Array(128)
for (const [i, c] of [...'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'].entries()) CODE[c.charCodeAt(0)] = i

// Calls `each(line, column, source, sourceLine, sourceColumn)`, all from 0, in the order of the script.
export function eachPart(mappings, each) {
  let line = 0, column = 0, source = 0, sourceLine = 0, sourceColumn = 0, i = 0
  const number = () => {
    let value = 0, shift = 0, digit
    do { digit = CODE[mappings.charCodeAt(i++)]; value += (digit & 31) * 2 ** shift; shift += 5 } while (digit & 32)
    return value % 2 ? -((value - 1) / 2) : value / 2
  }
  const isEnd = () => i >= mappings.length || mappings[i] === ',' || mappings[i] === ';'
  while (i < mappings.length) {
    if (mappings[i] === ';') { line++; column = 0; i++; continue }
    if (mappings[i] === ',') { i++; continue }
    column += number()
    if (isEnd()) continue
    source += number(); sourceLine += number(); sourceColumn += number()
    if (!isEnd()) number()
    each(line, column, source, sourceLine, sourceColumn)
  }
}

const lineStarts = (text) => { const s = [0]; for (let i = text.indexOf('\n'); i >= 0; i = text.indexOf('\n', i + 1)) s.push(i + 1); return s }

// The functions of a source, each with the text that is its own: an inner function counts there only with its head.
// Unit 0 is everything outside of functions. A source that can't be parsed is one unit.
export function readUnits(name, text, parse) {
  const units = [{ key: '', start: 0, end: text.length, inner: [], line: 0 }]
  let tree
  try { tree = parse(text, name) } catch { tree = null }
  const walk = (node, unit) => {
    if (Array.isArray(node)) { for (const n of node) walk(n, unit); return }
    if (!node || typeof node.type !== 'string') return
    if (/Function|^ObjectMethod$|^Class(Private)?Method$/.test(node.type) && node.body?.type && node.start !== undefined && !/^TS|TypeAnnotation$/.test(node.type)) {
      const u = { key: `${unit.key}${unit.key && '.'}${unit.inner.length}`, start: node.start, end: node.end, body: node.body.start, inner: [], line: node.loc?.start.line ?? 0 }
      unit.inner.push(u)
      units.push(u)
      unit = u
    }
    for (const k in node) if (k !== 'loc' && k !== 'extra' && !k.endsWith('Comments') && k !== 'errors' && k !== 'tokens') { const v = node[k]; if (v && typeof v === 'object') walk(v, unit) }
  }
  if (tree) walk(tree.program ?? tree, units[0])
  for (const u of units) {
    let own = '', at = u.start
    for (const f of u.inner.toSorted((a, b) => a.start - b.start)) { own += text.slice(at, f.body) + '\0'; at = f.end }
    u.print = hash(own + text.slice(at, u.end))
  }
  return units
}

// For each place of a script that a source map names, which unit of which source it comes from.
export function linkUnits(script, map, unitsOf) {
  const starts = lineStarts(script), parts = [], tables = map.sourcesContent.map((text, i) => {
    const units = unitsOf(i)
    if (!units) return null
    // Units nest, so painting the outer ones first leaves the innermost at each place where one starts or ends.
    const marks = [...new Set(units.flatMap((u) => [u.start, u.end]))].sort((a, b) => a - b), of = new Array(marks.length).fill(0)
    const place = new Map(marks.map((m, k) => [m, k]))
    units.forEach((u, k) => of.fill(k, place.get(u.start), place.get(u.end)))
    return { marks, of, starts: lineStarts(text), found: new Set() }
  })
  eachPart(map.mappings, (line, column, source, sourceLine, sourceColumn) => {
    const t = tables[source]
    if (!t) return
    const at = t.starts[sourceLine] + sourceColumn
    let low = 0, high = t.marks.length
    while (low < high) { const mid = (low + high) >> 1; if (t.marks[mid] <= at) low = mid + 1; else high = mid }
    const unit = t.of[Math.max(low - 1, 0)]
    t.found.add(unit)
    parts.push([starts[line] + column, source, unit])
  })
  parts.sort((a, b) => a[0] - b[0])
  return { parts, found: tables.map((t) => t?.found) }
}

// The units that ran: every source place inside a function of the script that was called. So code that the builder moved into
// another function counts with that one. A unit that the map doesn't mention counts as soon as its source was loaded.
// What is outside of functions isn't told apart here, since builders copy constants from one source into scripts of others.
export function unitsThatRan({ parts, found }, functions, unitsOf, add) {
  const all = functions.toSorted((a, b) => a[0] - b[0] || b[1] - a[1]), open = [], loaded = new Set()
  let next = 0
  for (const [at, source, unit] of parts) {
    while (next < all.length && all[next][0] <= at) { while (open.length && open.at(-1)[1] <= all[next][0]) open.pop(); open.push(all[next++]) }
    while (open.length && open.at(-1)[1] <= at) open.pop()
    loaded.add(source)
    if (!open.length || open.at(-1)[2]) add(source, unit)
  }
  for (const source of loaded) unitsOf(source).forEach((_, k) => { if (!found[source].has(k)) add(source, k) })
}
