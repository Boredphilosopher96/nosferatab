// Asks real Chromium what scripts see of styles and sheets, for the V8 tests to compare.
// Run from the repository root: node tools/cssom-oracle/generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const { PAGE, STYLE, SHEETS } = require('./cases.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\0/g, '\\0').replace(/\$/g, '$$$$') + '"';
(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 800, height: 600 } });
  const ask = async (list) => {
    await page.setContent(PAGE);
    const out = [];
    for (const code of list) out.push([code, JSON.stringify(await page.evaluate(c => { const v = (0, eval)(c); return v === undefined ? null : v; }, code))]);
    return out;
  };
  const tables = [['CSSOM_STYLE', await ask(STYLE)], ['CSSOM_SHEETS', await ask(SHEETS)]];
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('app/cssom_data_tests.blood', [
    `/// What scripts see of styles and sheets, from Chromium ${version}. Written by`,
    '/// tools/cssom-oracle/generate.js. Do not edit.', 'namespace nosferatab', '', `priv const CSSOM_PAGE: str = ${q(PAGE)}`,
    ...tables.flatMap(([name, rows]) => [`priv const ${name}: [(str, str); ${rows.length}] = [`, ...rows.map(r => `    (${q(r[0])}, ${q(r[1])})`), ']']), ''].join('\n'));
  console.log(version, tables.map(t => t[1].length));
})();
