// Drives Nosferatab with the other tools that speak the DevTools protocol: Puppeteer, Lighthouse and
// Chrome DevTools MCP. check.mjs runs it. By itself, also with the path of
// Chromium's `chrome` (its headless shell closes a dialog before DevTools MCP can answer it):
//
//   node harness/playwright/clients.mjs out/nosferatab
import puppeteer from 'puppeteer-core'
import { Client } from '@modelcontextprotocol/sdk/client/index.js'
import { StdioClientTransport } from '@modelcontextprotocol/sdk/client/stdio.js'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import http from 'node:http'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const executablePath = path.resolve(process.argv[2] ?? 'out/nosferatab')
const args = path.basename(executablePath).includes('chrom') ? ['--no-sandbox'] : []
const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'nosferatab-clients-'))
process.env.NOSFERATAB_HOME = path.join(folder, 'home')

const page = (body) => `<!doctype html><html lang="en"><head><title>Shop</title><link rel="stylesheet" href="/app.css">
<meta name="viewport" content="width=device-width"><meta name="description" content="A small shop"></head><body><main>${body}</main></body></html>`
const files = {
  '/': ['text/html', page(`<h1>Shop</h1><p id="out">empty</p><label>Name <input id="name"></label>
<button id="buy" onclick="out.textContent = 'bought ' + document.querySelector('#name').value">Buy</button>
<button id="delete" onclick="out.textContent = confirm('Sure?')">Delete</button>
<a href="/second">Second page</a><img src="/pic.svg" alt="A square" width="50" height="50">
<iframe src="/frame" title="Inner"></iframe><script src="/app.js"></script>`)],
  '/second': ['text/html', page('<h1>Second</h1>')],
  '/frame': ['text/html', page('<p>inside</p>')],
  '/bad': ['text/html', page('<h1>Bad</h1><p style="color: #ccc">pale</p><img src="/pic.svg"><input>')],
  '/app.css': ['text/css', 'h1 { color: rgb(0, 0, 128) } .unused { color: red }'],
  '/app.js': ['text/javascript', 'console.log("ready", { a: 1 })'],
  '/pic.svg': ['image/svg+xml', '<svg xmlns="http://www.w3.org/2000/svg" width="50" height="50"><rect width="50" height="50" fill="green"/></svg>'],
  '/robots.txt': ['text/plain', 'User-agent: *\nAllow: /\n'],
}
const server = http.createServer((request, answer) => {
  if (request.url === '/echo') return void request.pipe(answer)
  const [type, text] = files[request.url] ?? []
  if (type) answer.setHeader('content-type', `${type};charset=utf-8`)
  else answer.statusCode = 404
  answer.end(text)
})
await new Promise((done) => server.listen(0, '127.0.0.1', done))
const site = `http://127.0.0.1:${server.address().port}`

const tests = {
  async 'Puppeteer writes, clicks and answers a dialog'(tab) {
    await tab.goto(`${site}/`, { waitUntil: 'networkidle0' })
    await tab.locator('#name').fill('Eve')
    await tab.locator('::-p-aria(Buy)').click()
    assert.equal(await tab.$eval('#out', (e) => e.textContent), 'bought Eve')
    tab.once('dialog', (dialog) => dialog.accept())
    await tab.click('#delete')
    assert.equal(await tab.$eval('#out', (e) => e.textContent), 'true')
    await Promise.all([tab.waitForNavigation(), tab.click('a')])
    await tab.goBack()
    assert.equal(tab.url(), `${site}/`)
  },
  async 'Puppeteer sets a document and waits for what it loads'(tab) {
    await tab.goto(`${site}/`)
    await tab.setContent('<h1>Hi</h1><img src="/pic.svg">', { waitUntil: 'load' })
    assert.deepEqual(await tab.evaluate(() => [document.querySelector('h1').textContent, document.images[0].complete]), ['Hi', true])
  },
  async 'Puppeteer gets an empty 404'(tab) {
    assert.equal((await tab.goto(`${site}/none`)).status(), 404)
    assert.equal(tab.url(), `${site}/none`)
  },
  async 'Puppeteer reads and answers requests'(tab) {
    await tab.goto(`${site}/`)
    const [sent] = await Promise.all([
      tab.waitForRequest((r) => r.url().endsWith('/echo')),
      tab.evaluate(async () => (await fetch('/echo', { method: 'POST', body: 'x'.repeat(100_000) })).text()),
    ])
    assert.equal((await sent.fetchPostData()).length, 100_000)
    await tab.setRequestInterception(true)
    tab.on('request', (r) => r.url().endsWith('/api') ? r.respond({ status: 201, body: 'mine' }) : r.continue())
    assert.equal(await tab.evaluate(async () => (await fetch('/api')).text()), 'mine')
  },
  async 'Puppeteer changes the window, takes pictures and measures what is used'(tab) {
    await tab.setViewport({ width: 390, height: 844, deviceScaleFactor: 2, isMobile: true, hasTouch: true })
    await tab.coverage.startCSSCoverage()
    await tab.goto(`${site}/`)
    const picture = Buffer.from(await tab.screenshot())
    assert.deepEqual([picture.readUInt32BE(16), picture.readUInt32BE(20)], [780, 1688])
    const [sheet] = await tab.coverage.stopCSSCoverage()
    assert.deepEqual(sheet.ranges.map((r) => sheet.text.slice(r.start, r.end).trim()), ['h1 { color: rgb(0, 0, 128) }'])
  },
  async 'Puppeteer records a timeline with requests and pictures'(tab) {
    await tab.tracing.start({ screenshots: true })
    await tab.goto(`${site}/`)
    await tab.screenshot()
    const { traceEvents } = JSON.parse(Buffer.from(await tab.tracing.stop()).toString())
    const urls = traceEvents.filter((e) => e.name === 'ResourceSendRequest').map((e) => e.args.data.url)
    assert(urls.includes(`${site}/`) && urls.includes(`${site}/app.css`), `requests: ${urls}`)
    assert(traceEvents.some((e) => e.name === 'Screenshot'), 'no pictures')
  },
  async 'Lighthouse audits a page in every category'(tab) {
    const { default: lighthouse } = await import('lighthouse')
    const { lhr } = await lighthouse(`${site}/bad`, { logLevel: 'error' }, undefined, tab)
    assert.equal(lhr.runtimeError, undefined)
    const broken = Object.values(lhr.audits).filter((a) => a.scoreDisplayMode === 'error')
    assert.deepEqual(broken.map((a) => `${a.id}: ${a.errorMessage}`), [])
    for (const c of Object.values(lhr.categories)) assert(c.score > 0, `${c.id} has no score`)
    for (const id of ['color-contrast', 'image-alt', 'label']) assert.equal(lhr.audits[id].score, 0, id)
    assert.equal(lhr.audits['document-title'].score, 1)
  },
  async 'Chrome DevTools MCP uses a page'() {
    const program = fileURLToPath(import.meta.resolve('chrome-devtools-mcp/package.json'))
    const { bin } = JSON.parse(fs.readFileSync(program, 'utf8'))
    const client = new Client({ name: 'nosferatab-check', version: '1' })
    await client.connect(new StdioClientTransport({
      command: process.execPath, stderr: 'ignore', env: { ...process.env },
      args: [path.join(path.dirname(program), bin['chrome-devtools-mcp']), '--executablePath', executablePath, '--headless', '--isolated',
        '--no-usage-statistics', '--no-performance-crux', '--no-page-id-routing', ...args.map((a) => `--chromeArg=${a}`)],
    }))
    const call = async (name, given = {}) => {
      const { content, isError } = await client.callTool({ name, arguments: given }, undefined, { timeout: 40_000 })
      const text = content.map((c) => c.text ?? c.type).join('\n')
      assert(!isError, `${name}: ${text}`)
      return text
    }
    try {
      assert.match(await call('new_page', { url: `${site}/` }), /Shop \(http/)
      const outline = await call('take_snapshot')
      const uid = (name) => outline.split('\n').find((l) => l.includes(`"${name}"`)).match(/uid=(\S+)/)[1]
      await call('fill', { uid: uid('Name'), value: 'Eve' })
      assert.match(await call('click', { uid: uid('Buy'), includeSnapshot: true }), /bought Eve/)
      await call('click', { uid: uid('Delete') })
      await call('handle_dialog', { action: 'accept' })
      assert.match(await call('evaluate_script', { function: '() => out.textContent' }), /true/)
      assert.match(await call('list_console_messages'), /ready/)
      assert.match(await call('list_network_requests'), /app\.css/)
      assert.match(await call('take_screenshot'), /image/)
      assert.match(await call('performance_start_trace', { reload: true, autoStop: true }), /LCP/)
      assert.match(await call('lighthouse_audit', { mode: 'snapshot' }), /Accessibility: \d/)
    } finally {
      await client.close()
    }
  },
}

const browser = await puppeteer.launch({ executablePath, args })
let failed = 0
for (const [name, test] of Object.entries(tests)) {
  const context = await browser.createBrowserContext()
  const start = Date.now()
  try {
    const tab = await context.newPage()
    tab.setDefaultTimeout(10_000)
    await test(tab)
    console.log(`ok      ${name} (${Date.now() - start} ms)`)
  } catch (e) {
    failed += 1
    console.log(`failed  ${name}\n${e.stack}`)
  }
  await context.close()
}
await browser.close()
server.close()
fs.rmSync(folder, { recursive: true, force: true })
process.exit(failed ? 1 : 0)
