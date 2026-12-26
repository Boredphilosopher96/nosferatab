// Asks real Chromium how it parses and matches CSS, and writes its answers as Blood tests.
// Run from the repository root with Playwright installed: node tools/css-oracle/generate.js
const { launch } = require('../pinned.js');
const fs = require('fs');
const { selectors, rules, media, trees, matching, cascades } = require('./cases.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\r/g, '\\r').replace(/\0/g, '\\0').replace(/\$/g, '$$$$') + '"';
const table = (name, rows) => `priv const ${name}: [str; ${rows.length}] = [\n${rows.map(r => '    ' + q(r)).join('\n')}\n]\n`;
(async () => {
  const browser = await launch();
  const page = await browser.newPage({ viewport: { width: 1280, height: 720 } });
  await page.setContent('<!doctype html>');
  const valid = await page.evaluate(list => list.map(s => {
    const sheet = new CSSStyleSheet();
    sheet.replaceSync(s + '{}');
    return sheet.cssRules.length === 1 && sheet.cssRules[0].selectorText !== undefined;
  }), selectors);
  const dumps = await page.evaluate(list => list.map(text => {
    const style = document.createElement('style');
    style.textContent = text;
    document.head.append(style);
    const dump = r => {
      let out = r.constructor.name.replace(/^CSS/, '').replace(/Rule$/, '');
      if (out === 'NestedDeclarations' ) out = 'NestedDecls';
      if (out === 'Margin') out = 'PageMargin';
      if (out === 'FunctionDeclarations') out = 'FunctionDecls';
      const names = r.style && out !== 'FontFace' ? Array.from(r.style, (_, i) => r.style.item(i)).map(n => n + (r.style.getPropertyPriority(n) ? '!' : '')) : [];
      if (names.length) out += '[' + names.join() + ']';
      const inner = r.cssRules ? [...r.cssRules].map(dump) : [];
      return inner.length ? out + '{' + inner.join(' ') + '}' : out;
    };
    const out = [...style.sheet.cssRules].map(dump).join(' ');
    style.remove();
    return out;
  }), rules);
  const queries = await page.evaluate(list => list.map(s => matchMedia(s).matches), media);
  const found = [];
  for (const [i, html] of trees.entries()) {
    await page.setContent(html);
    // A tree is written as one line for each element: depth, name, attributes.
    const tree = await page.evaluate(() => {
      const rows = [];
      const walk = (n, d) => {
        n.__i = rows.length;
        rows.push([d, n.localName, n.namespaceURI.includes('svg') ? 's' : 'h', ...[...n.attributes].flatMap(a => [a.name, a.value])].join('\t'));
        for (const c of n.childNodes) {
          if (c.nodeType === 1) walk(c, d + 1);
          else if (c.nodeType === 3) rows.push([d + 1, '#', c.data.replace(/\s+/g, ' ')].join('\t'));
        }
      };
      walk(document.documentElement, 0);
      return rows;
    });
    const quirks = await page.evaluate(() => document.compatMode === 'BackCompat');
    found.push(['=' + (quirks ? 'q' : ''), ...tree]);
    const hits = await page.evaluate(list => list.map(s => {
      try { return [...document.querySelectorAll(s)].map(n => n.__i).join() } catch (e) { return 'invalid' }
    }), matching);
    if (i === 0) {
      // The winner of `--w`, for every element. Only specificity, scope and order decide.
      const wins = await page.evaluate(list => {
        CSS.registerProperty({ name: '--w', syntax: '*', inherits: false, initialValue: '0' });
        return list.map(text => {
          const sheet = new CSSStyleSheet();
          sheet.replaceSync(text);
          document.adoptedStyleSheets = [sheet];
          return [...document.querySelectorAll('*')].map(n => getComputedStyle(n).getPropertyValue('--w')).join('');
        });
      }, cascades);
      cascades.forEach((s, j) => found.push(['!' + s, wins[j]]));
    }
    matching.forEach((s, j) => found.push(['?' + s, hits[j]]));
  }
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('engine/css/chromium_data_tests.blood', [
    `/// Chromium ${version}'s answers, written by tools/css-oracle/generate.js. Do not edit.`, 'namespace nt.css', '',
    table('SELECTORS', selectors.map((s, i) => (valid[i] ? '+' : '-') + s)),
    table('RULES', rules.flatMap((s, i) => [s, dumps[i]])),
    table('MEDIA', media.map((s, i) => (queries[i] ? '+' : '-') + s)),
    table('MATCHES', found.flat()),
  ].join('\n'));
})();
