// Records what Chromium's accessibility tree says about the pages in engine/inspect/ax_cases.txt.
//
//   node tools/ax-oracle/generate.js <chrome-headless-shell of the pinned version> <cases file> [out file]
//
// The file holds cases of the form
//   #page <name>
//   <html>
//   #tree
//   <one line per exposed node>
// and this script rewrites every #tree part. Ignored nodes are left out, and so are the boxes of single
// lines (InlineTextBox) and the properties that name other nodes.
const fs = require('fs')
const { chromium } = require('playwright')

const RELATED = new Set(['activedescendant', 'controls', 'describedby', 'details', 'errormessage', 'flowto', 'labelledby', 'owns', 'root', 'hiddenRoot', 'actions'])

function shown(v) { return typeof v === 'string' ? JSON.stringify(v) : String(v) }

function print(nodes) {
  const byId = new Map(nodes.map(n => [n.nodeId, n]))
  const out = []
  const visit = (id, depth) => {
    const n = byId.get(id)
    if (!n) return
    const role = n.role && n.role.value
    if (role === 'InlineTextBox') return
    if (!n.ignored) {
      let s = ' '.repeat(depth * 2) + role
      if (n.name && n.name.value) s += ' ' + JSON.stringify(n.name.value)
      if (n.value && n.value.value !== '') s += ' value=' + shown(n.value.value)
      if (n.description && n.description.value) s += ' description=' + shown(n.description.value)
      for (const p of n.properties || []) if (!RELATED.has(p.name)) s += ` ${p.name}=${shown(p.value.value)}`
      out.push(s)
      depth++
    }
    for (const c of n.childIds || []) visit(c, depth)
  }
  visit(nodes.find(n => !n.parentId).nodeId, 0)
  return out.join('\n')
}

async function main() {
  const [chrome, path, to] = process.argv.slice(2)
  const cases = fs.readFileSync(path, 'utf8').split(/^#page /m).slice(1).map(text => {
    const end = text.indexOf('\n')
    return { name: text.slice(0, end), html: text.slice(end + 1).split(/^#tree\n?/m)[0].replace(/\n+$/, '') }
  })
  const browser = await chromium.launch({ executablePath: chrome })
  const page = await browser.newPage({ viewport: { width: 1280, height: 720 } })
  const cdp = await page.context().newCDPSession(page)
  await cdp.send('Accessibility.enable')
  let out = ''
  for (const c of cases) {
    // A new document each time: `setContent` would keep the old one.
    const url = 'http://ax.test/'
    await page.route(url, r => r.fulfill({ contentType: 'text/html; charset=utf-8', body: c.html }))
    await page.goto(url)
    await page.unroute(url)
    const { nodes } = await cdp.send('Accessibility.getFullAXTree')
    out += `#page ${c.name}\n${c.html}\n#tree\n${print(nodes)}\n`
  }
  await browser.close()
  fs.writeFileSync(to || path, out)
}

main().catch(e => { console.error(e); process.exit(1) })
