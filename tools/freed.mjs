// Scripts read much of the tree in place, from tables that move when they grow. This changes a page in random order by
// every way that can move them, and reads it in place after each step, while the system overwrites freed memory. A read
// of an old table then gives a wrong answer or crashes. tools/crash-test.mjs runs it.
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import assert from 'node:assert/strict'

const start = `
  const seen = document.getElementById('seen'), all = [], list = document.getElementsByTagName('i')
  const check = (what) => {
    const ok = seen.classList.contains('x') && seen.className === 'x y' && seen.getAttribute('data-a') === 'value' && seen.id === 'seen' &&
      seen.hasAttribute('data-a') && !seen.hasAttribute('data-b') && seen.parentNode === document.body && seen.firstChild.nodeValue === 'text' && list[1].id === 'second'
    if (!ok) throw Error('wrong after ' + what)
  }
`
const shapes = {
  'a first style': `for (let i = 0; i < 3000; i++) { const e = document.createElement('div'); e.style.color = 'red'; all.push(e); check(i) }`,
  'every way': `
    let seed = SEED
    const pick = (n) => (seed = (seed * 48271) % 2147483647) % n
    const box = document.getElementById('box'), field = document.getElementById('field')
    const some = () => all[pick(all.length)]
    const made = () => { const e = document.createElement('b'); all.push(e); return e }
    made()
    const ways = {
      style: (i) => { made().style.width = i + 'px' },
      number: (i) => { made().style.opacity = i / 5000 },
      setProperty: (i) => { made().style.setProperty('height', i + 'px') },
      custom: (i) => { made().style.setProperty('--c' + pick(50), 'v' + i) },
      styleAgain: (i) => { some().style.width = i + 'em' },
      removeProperty: () => { some().style.removeProperty('width') },
      cssText: (i) => { made().style.cssText = 'left: ' + i + 'px' },
      readStyle: () => some().style.width,
      computed: () => getComputedStyle(some()).width,
      computedAll: () => { const s = getComputedStyle(seen); return s.length + s[0] + s.getPropertyValue('color') },
      measure: () => some().offsetWidth,
      rect: () => some().getBoundingClientRect().x,
      visible: () => some().checkVisibility(),
      now: () => Date.now(),
      className: (i) => { made().className = 'k' + i },
      addClass: (i) => { some().classList.add('n' + i) },
      setAttribute: (i) => { made().setAttribute('data-n' + pick(9), 'long value number ' + i) },
      dataset: (i) => { made().dataset.k = i },
      removeAttribute: () => { some().removeAttribute('class') },
      append: () => { box.append(some()) },
      appendChild: () => { const e = made(); e.textContent = 'words'; box.appendChild(e) },
      remove: () => { some().remove() },
      html: (i) => { made().innerHTML = '<u class=a' + i + ' style="top:1px">1</u><s title=t>2</s>' },
      clone: () => { all.push(some().cloneNode(true)) },
      focus: (i) => { field.focus(); field.hidden = !!(i & 1); field.setAttribute('tabindex', i) },
      select: () => { field.hidden = false; field.select() },
      event: (i) => { seen.onclick = () => { made().style.top = i + 'px' }; seen.click() },
      image: (i) => { document.createElement('img').alt = 'a' + i },
      text: (i) => { made().append('t' + i) },
    }
    const names = Object.keys(ways)
    for (let i = 0; i < 6000; i++) { const n = names[pick(names.length)]; check('nothing'); ways[n](i); check(n + ' at ' + i) }`,
}

export function checkFreed(program) {
  program = path.resolve(program)
  const dir = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'nt-freed-')))
  try {
    for (const [name, script] of Object.entries(shapes)) {
      for (const seed of name === 'every way' ? [1, 2, 3, 4] : [0]) {
        fs.writeFileSync(path.join(dir, 'page.html'), `<!doctype html><body><p id=seen class="x y" data-a=value>text</p><i></i><i id=second></i><input id=field><div id=box></div><script>${start}${script.replace('SEED', seed + 7)}\nconsole.log('all right')</script>`)
        // The first is for Linux, the others are for macOS.
        const env = { ...process.env, MALLOC_PERTURB_: '85', MallocScribble: '1', MallocPreScribble: '1' }
        const r = spawnSync(program, ['capture', 'page.html', '--out', 'out'], { cwd: dir, env: { ...env, PWD: dir }, encoding: 'utf8', timeout: 60_000 })
        assert.equal(r.status, 0, `${name}, ${seed}: ${r.signal ?? r.status}\n${r.stderr}`)
        const said = fs.readFileSync(path.join(dir, 'out/report.json'), 'utf8')
        assert.match(said, /all right/, `${name}, ${seed}:\n${said.slice(0, 2000)}`)
      }
    }
  } finally { fs.rmSync(dir, { recursive: true, force: true }) }
  console.log('scripts read no tree that was freed')
}
