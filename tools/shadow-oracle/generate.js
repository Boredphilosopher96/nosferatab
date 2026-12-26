// Asks real Chromium how styles cross the borders of shadow trees, and writes a script whose answer
// the V8 tests compare. Run from the repository root: node tools/shadow-oracle/generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const { PAGE, TREE, INNER, CASES, STEPS } = require('./cases.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\$/g, '$$$$') + '"';
// Everything that is measured is a block, so that `width` shows.
const SETUP = `h = document.getElementById('h');
root = h.attachShadow({ mode: 'open' }); root.innerHTML = ${JSON.stringify(TREE)};
j = root.getElementById('j'); inner = j.attachShadow({ mode: 'open' }); inner.innerHTML = ${JSON.stringify(INNER)};
document.documentElement.style.width = '1000px';
for (const id of ['s', 't', 'lost', 'out']) globalThis[id] = document.getElementById(id);
for (const id of ['own', 'p', 'n', 'm']) globalThis[id] = root.getElementById(id);
q = inner.getElementById('q'); doc = document.getElementById('doc');
for (const e of [h, s, t, lost, out, p, j, q, root.querySelector('section')]) e.style.display = 'block';
show = () => [h, s, t, lost, out, p, root.querySelector('section'), j, q, n].map(e => e.offsetWidth).join();
set = (a, b) => { doc.textContent = a; own.textContent = b; return show() };`;
(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1280, height: 720 } });
  const fresh = async () => { await page.setContent(PAGE); await page.evaluate(SETUP); };
  const rows = [];
  await fresh();
  for (const [a, b] of CASES) {
    const code = `set(${JSON.stringify(a)}, ${JSON.stringify(b)})`;
    rows.push([code, await page.evaluate(code)]);
  }
  const steps = [];
  for (const [a, b, list] of STEPS) {
    await fresh();
    steps.push([]);
    for (const code of [`set(${JSON.stringify(a)}, ${JSON.stringify(b)})`, ...list.map(x => `${x}; show()`)]) steps.at(-1).push([code, await page.evaluate(code)]);
  }
  const version = browser.version();
  await browser.close();
  const table = (name, rows) => [`priv const ${name}: [(str, str); ${rows.length}] = [`, ...rows.map(r => `    (${q(r[0])}, ${q(JSON.stringify(r[1]))})`), ']'];
  fs.writeFileSync('app/shadow_data_tests.blood', [
    `/// Widths of the elements of one page under different sheets, from Chromium ${version}. Written by`,
    '/// tools/shadow-oracle/generate.js. Do not edit.', 'namespace nosferatab', '',
    `priv const SHADOW_PAGE: str = ${q(PAGE)}`, `priv const SHADOW_SETUP: str = ${q(SETUP)}`,
    ...table('SHADOW_CASES', rows), ...table('SHADOW_STEPS', steps.flat()), ''].join('\n'));
  console.log(version, rows.length, steps.flat().length);
})();
