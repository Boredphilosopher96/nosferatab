// Asks Chromium which typed values (CSS Typed OM) each property takes, and writes engine/script/typed_table.blood.
// Needs Playwright with Chromium.
//   node tools/css-typed.js
const { launch } = require('./pinned.js');
const fs = require('fs');

const grammar = fs.readFileSync('tools/css-grammar.txt', 'utf8');
const known = [...fs.readFileSync('engine/css/kw.blood', 'utf8').matchAll(/const (\w+): u16/g)].map(x => x[1].toLowerCase().replace(/_/g, '-').replace(/^(webkit|internal)-/, '-$1-'));
const words = [...new Set([...known, ...[...grammar.matchAll(/(?<![\w-])-?[a-z][a-z-]+[a-z]/g)].map(x => x[0])])].filter(w => w !== 'unknown' && !w.startsWith('-internal-'));

const ask = words => {
  const box = document.createElement('div'), all = {};
  document.body.append(box);
  box.style.backgroundImage = 'url(a.png)';
  const image = box.attributeStyleMap.get('background-image'), map = box.attributeStyleMap;
  // One value for each letter in the table.
  const samples = {
    L: CSS.px(1), P: CSS.percent(1), A: CSS.deg(1), T: CSS.s(1), N: CSS.number(1), F: CSS.fr(1), I: image,
    X: new CSSTransformValue([new CSSRotate(CSS.deg(1))]), O: new CSSPositionValue(CSS.px(1), CSS.px(1)),
  };
  // Values out of range are kept in a `calc()`.
  const strange = { '-': [CSS.px(-1), CSS.percent(-1), CSS.s(-1), CSS.number(-1)], '.': [CSS.number(1.5)], 0: [CSS.number(0)], '>': [CSS.number(2000)] };
  const put = (name, ...values) => {
    box.style.cssText = '';
    try { map.set(name, ...values); } catch { return; }
    return box.style.cssText.replace(/^[^:]*: /, '').replace(/;$/, '');
  };
  const names = new Set([...getComputedStyle(box), ...words.filter(w => CSS.supports(w, 'inherit'))]);
  for (const name of names) {
    const types = Object.keys(samples).filter(k => put(name, samples[k]) !== undefined).join('');
    const wraps = Object.keys(strange).filter(k => strange[k].some(v => put(name, v)?.startsWith('calc('))).join('');
    // `~` when no value of the property is read as an object of its own
    const read = [...Object.values(samples), ...words.filter(w => !/^(inherit|initial|unset|revert|revert-layer|revert-rule)$/.test(w))].filter(v => CSS.supports(name, `${v}`)).map(v => CSSStyleValue.parse(name, `${v}`));
    const none = read.length > 0 && read.every(v => v.constructor === CSSStyleValue) ? '~' : '';
    let repeats = '';
    box.style.cssText = '';
    try {
      map.append(name);
      const one = Object.values(samples).find(v => put(name, v) !== undefined) ?? words.find(w => CSS.supports(name, w));
      repeats = /,/.test(put(name, one, one) ?? ',') ? ',' : '_';
    } catch { }
    const takes = [], refuses = [], beyond = [];
    for (const w of words) {
      const taken = !!put(name, new CSSKeywordValue(w)), fits = CSS.supports(name, w);
      if (taken) takes.push(w);
      if (taken && !fits) beyond.push(w);
      if (!taken && fits) refuses.push(w);
    }
    const wide = /^(inherit|initial|unset|revert|revert-layer)$/, own = takes.filter(w => !wide.test(w));
    // All that the grammar takes, or that but for some, or only some.
    let keywords = '-';
    if (own.length) {
      const change = [...beyond.map(w => `+${w}`), ...refuses.map(w => `!${w}`)];
      keywords = change.length <= own.length ? change.join('') : `=${own.join('=')}`;
    }
    if (types || own.length || repeats) all[name] = `${types};${wraps}${none};${repeats};${keywords}`;
  }
  return all;
};

(async () => {
  const browser = await launch();
  const page = await browser.newPage();
  await page.setContent('<!doctype html>');
  const all = await page.evaluate(ask, words), groups = {};
  for (const [name, row] of Object.entries(all)) (groups[row] ??= []).push(name);
  const rows = Object.entries(groups).map(([row, names]) => `${row}:${names.join(' ')}`);
  fs.writeFileSync('engine/script/typed_table.blood', `/// What CSS Typed OM lets properties take, as Chromium ${browser.version()} does. Written by tools/css-typed.js.
/// Do not edit.
namespace nt.script

/// A line is \`types;out of range;list;keywords:properties\`. The types are Length, Percentage, Angle, Time, Number,
/// Flex, Image, transform (X) and position (O). Out of range are values below 0 (\`-\`), with a fraction, 0, and
/// above 1000; \`~\` stands for no object of its own when read. A list has a comma or a space (\`_\`) between its values. The keywords are those of the grammar, with
/// others (\`+\`) or without some (\`!\`), only some (\`=\`), or none (\`-\`). Properties that are missing take none of it.
pub const TYPED_TABLE: str = r#"
${rows.join('\n')}
"#
`);
  await browser.close();
})();
