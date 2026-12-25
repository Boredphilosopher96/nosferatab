// Asks real Chromium for computed styles and writes them as Blood data.
// Run from the repository root with Playwright's Chromium: node tools/style-oracle/generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const pages = require('./pages.js');
const props = require('./props.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\$/g, '$$$$') + '"';
(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1280, height: 720 } });
  const out = [];
  const read = ([props, only]) => {
    const colors = props.filter(p => /color$/.test(p));
    const one = n => {
      const map = n.computedStyleMap(), style = getComputedStyle(n);
      return props.map(p => colors.includes(p) ? style.getPropertyValue(p) : String(map.get(p)));
    };
    if (only) {
      const x = document.createElement('x-y');
      x.style.all = 'initial';
      document.body.append(x);
      return one(x);
    }
    return [...document.querySelectorAll('html, body, body *')].map(n => [n.localName, ...one(n)]);
  };
  await page.setContent('<!doctype html><body>');
  const initial = await page.evaluate(read, [props, true]);
  out.push(initial.map((v, i) => props[i] + ': ' + v).join('; '));
  for (const html of pages) {
    await page.setContent(html);
    out.push('=' + html);
    for (const [name, ...values] of await page.evaluate(read, [props, false])) {
      out.push(name + '|' + values.map((v, i) => v === initial[i] ? '' : props[i] + ': ' + v).filter(x => x).join('; '));
    }
  }
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('engine/page/style_data_tests.blood', [
    `/// Chromium ${version}'s computed styles, written by tools/style-oracle/generate.js. Do not edit. The`,
    '/// first row has the initial values. A row that starts with `=` is a page, and the rows after it are',
    '/// its elements, with the values that are not initial.',
    'namespace nt.page', '', `priv const STYLES: [str; ${out.length}] = [`, ...out.map(s => '    ' + q(s)), ']', ''].join('\n'));
  console.log(version, out.length);
})();
