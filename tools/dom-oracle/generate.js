// Asks real Chromium what members of elements answer, for the V8 tests to compare.
// Run from the repository root: node tools/dom-oracle/generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const { PAGE, MEMBERS, IMAGES, DOCUMENTS } = require('./cases.js');
const { XPATH_PAGE, XPATH } = require('./xpath.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\$/g, '$$$$') + '"';
(async () => {
  const browser = await chromium.launch();
  const ask = async list => {
    const page = await browser.newPage({ viewport: { width: 800, height: 600 } });
    await page.setContent(list === XPATH ? XPATH_PAGE : list === DOCUMENTS ? '<!doctype html><title>Page</title><body>' : PAGE);
    const out = [];
    for (const code of list) {
      out.push([code, JSON.stringify(await page.evaluate(c => { const v = (0, eval)(c); return v === undefined ? null : v; }, code))]);
      if (list === IMAGES) await page.waitForTimeout(100);
    }
    return out;
  };
  const tables = [['DOM_MEMBERS', await ask(MEMBERS)], ['DOM_IMAGES', await ask(IMAGES)], ['DOM_DOCUMENTS', await ask(DOCUMENTS)], ['DOM_XPATH', await ask(XPATH)]];
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('app/dom_data_tests.blood', [
    `/// What members of elements answer, from Chromium ${version}. Written by`,
    '/// tools/dom-oracle/generate.js. Do not edit.', 'namespace nosferatab', '', `priv const DOM_PAGE: str = ${q(PAGE)}`, `priv const XPATH_PAGE: str = ${q(XPATH_PAGE)}`,
    ...tables.flatMap(([name, rows]) => [`priv const ${name}: [(str, str); ${rows.length}] = [`, ...rows.map(r => `    (${q(r[0])}, ${q(r[1])})`), ']']), ''].join('\n'));
  console.log(version, tables.map(t => t[1].length));
})();
