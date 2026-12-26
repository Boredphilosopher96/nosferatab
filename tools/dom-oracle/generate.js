// Asks real Chromium what scripts answer, for the V8 tests to compare.
// Run from the repository root: node tools/dom-oracle/generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const { DOCUMENTS } = require('./cases.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\$/g, '$$$$') + '"';
(async () => {
  const browser = await chromium.launch();
  const ask = async list => {
    const page = await browser.newPage({ viewport: { width: 800, height: 600 } });
    await page.setContent('<!doctype html><title>Page</title><body>');
    const out = [];
    for (const code of list) {
      out.push([code, JSON.stringify(await page.evaluate(c => { const v = (0, eval)(c); return v === undefined ? null : v; }, code))]);
    }
    return out;
  };
  const tables = [['DOM_DOCUMENTS', await ask(DOCUMENTS)]];
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('app/dom_data_tests.blood', [
    `/// What scripts answer, from Chromium ${version}. Written by`,
    '/// tools/dom-oracle/generate.js. Do not edit.', 'namespace nosferatab', '',
    ...tables.flatMap(([name, rows]) => [`priv const ${name}: [(str, str); ${rows.length}] = [`, ...rows.map(r => `    (${q(r[0])}, ${q(r[1])})`), ']']), ''].join('\n'));
  console.log(version, tables.map(t => t[1].length));
})();
