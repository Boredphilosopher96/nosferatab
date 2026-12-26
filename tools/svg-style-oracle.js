// Asks real Chromium which style the attributes of SVG elements stand for, as Blood tests.
// Run from the repository root, with Playwright installed: node tools/svg-style-oracle.js
const { chromium } = require('playwright');
const fs = require('fs');
const words = {
  fill: ['red', '#F00', 'url(#a)', 'url(#a) red', 'none', 'currentColor', 'context-fill', 'red;stroke:blue', 'red blue', 'rgb(1 2 3/.5)', 'rgb(1 2 3', 'transparent', 'inherit', 'var(--x,blue)', 'f00', 'RED ', 'url("#a;b") none', 'url("#a', 'red url(#a)', ''],
  stroke: ['blue', 'none', 'red!important', 'red/**/', 'red/*', 'a{}', 'red}'],
  'stroke-width': ['3', '3px', '-3', '50%', 'calc(1px + 2px)', '1e400', '3 4', '.5', '1.', '+7', ' 5 ', '1e1', '5foo'],
  'font-size': ['12', '12px', '-3', '50%', '2em', 'large', '5PX', '12;color:red', '012'],
  'stroke-dasharray': ['1,2', '1 2 3', '1px,2', '5%', 'none', '-1 2', '1,,2', '1 2,'],
  'stroke-linecap': ['round', 'ROUND', 'square', 'bad'], 'stroke-linejoin': ['round', 'bevel'], 'stroke-miterlimit': ['7', '7px'],
  'stroke-dashoffset': ['3'], 'stroke-opacity': ['.5', '50%'], 'fill-opacity': ['.5', '2'], 'fill-rule': ['evenodd'], 'clip-rule': ['evenodd'],
  opacity: ['.5', '50%', '2', '-1', '.5px'], color: ['red', 'inherit'], visibility: ['hidden'], 'paint-order': ['stroke', 'markers fill'], 'vector-effect': ['non-scaling-stroke'],
  'stop-color': ['red', 'currentcolor'], 'stop-opacity': ['.5'], 'clip-path': ['url(#a)'], 'mask-type': ['alpha'], 'pointer-events': ['none', 'bounding-box'], cursor: ['pointer'],
  'marker-start': ['url(#a)'], 'marker-mid': ['url(#a)'], 'marker-end': ['none'], 'font-family': ['serif', '"a b", c'], 'font-weight': ['bold'], 'font-style': ['italic'],
  'letter-spacing': ['3', 'normal', '1em'], 'word-spacing': ['3'], 'text-anchor': ['middle'], direction: ['rtl'], 'baseline-shift': ['3', 'super'], 'dominant-baseline': ['middle'],
  'shape-rendering': ['crispedges'], 'text-rendering': ['geometricPrecision'], 'color-interpolation': ['linearRGB'], 'flood-color': ['red'], 'flood-opacity': ['.5'], 'lighting-color': ['red'],
  isolation: ['isolate'], 'mix-blend-mode': ['multiply'], 'background-color': ['red'], margin: ['3'],
  transform: ['translate(3 4)', 'rotate(45)', 'rotate(45deg)', 'translate(3px,4px)', 'scale(2', 'none', 'matrix(1 0 0 1 3 4)', 'rotate(30 5 6)', '', 'translate(1 2) foo', 'scale(.1)'],
};
const cases = [];
for (const a in words) for (const v of words[a]) cases.push(['g', a, v, a]);
const tags = ['svg', 'g', 'path', 'rect', 'circle', 'ellipse', 'line', 'polygon', 'use', 'image', 'mask', 'symbol', 'foreignObject', 'tspan', 'linearGradient', 'pattern'];
for (const a of ['x', 'y', 'cx', 'cy', 'r', 'rx', 'ry']) for (const t of tags) cases.push([t, a, '7', a]);
for (const t of tags) cases.push([t, 'transform', 'scale(2)', 'transform']);
for (const v of ['5%', '-5', 'auto', '2em', 'bad', 'calc(1px + 2px)']) for (const [t, a] of [['rect', 'x'], ['circle', 'r'], ['rect', 'rx']]) cases.push([t, a, v, a]);
// Sizes of `svg` boxes: attributes by style by container.
const box = 'viewBox="0 0 24 12"';
const sized = ['', 'width=50', 'height=50', `width=48 ${box}`, `height=48 ${box}`, box, 'width=50%', `width=50% ${box}`, 'height=50%', `height=50% ${box}`, 'width=auto', 'width=""', 'width=-5', 'width=2em height=1in',
  'width=30 height=40', `width=30 height=40 ${box}`, 'width=50% height=50%', `width=100% height=100% ${box}`, `width=0 ${box}`, 'width=0 height=5', 'viewBox="0 0 0 5"', 'viewBox="0 0 5"', `width=50% height=40 ${box}`, `width=1e1px height=5vw ${box}`];
const styles = ['max-width:100%;height:auto', 'width:auto;height:20px', 'height:auto;width:20px', 'width:auto;max-height:20px', 'width:auto;height:auto;max-width:15px', 'width:auto;height:auto;min-width:60px', '', 'width:20px', 'height:20px', 'width:20px;height:30px', 'max-width:100px', 'max-height:20px', 'border:2px solid;padding:3px', 'width:auto;height:auto', 'width:100%', 'min-height:300px', 'float:left', 'aspect-ratio:3', 'margin:10px', 'box-sizing:border-box;padding:4px;width:30px'];
const around = [['<div style="width:400px">', '</div>'], ['<div style="width:400px;height:200px">', '</div>'], ['<div style="width:400px"><span style="display:inline-block">', '</span></div>'], ['<div style="width:400px;display:flex">', '</div>'], ['<div style="width:400px;position:relative"><span style="position:absolute">', '</span></div>']];
const boxes = around.flatMap(([a, b]) => sized.map(t => a + '|' + t + '|' + b));
const quote = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\$/g, '$$$$') + '"';
const escape = s => s.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;');
(async () => {
  // The pinned Chromium. Playwright's own is older.
  const { fetchChromium } = await import('../harness/runner/lib/chromium.mjs');
  const browser = await chromium.launch({ executablePath: await fetchChromium('chrome-headless-shell') });
  const page = await browser.newPage();
  const html = '<!doctype html><style>svg.one{fill:lime}</style><body style="font-size:20px"><svg class=one width=300 height=150>' + cases.map(([t, a, v]) => `<${t} ${a}="${escape(v)}"></${t}>`).join('') + '</svg>';
  await page.setContent(html);
  const got = await page.evaluate(props => [...document.querySelector('svg').children].map((e, i) => getComputedStyle(e).getPropertyValue(props[i])), cases.map(c => c[3]));
  if (got.length !== cases.length) throw new Error('the parser moved elements');
  const initial = await page.evaluate(props => { const e = document.createElementNS('http://www.w3.org/2000/svg', 'g'); document.body.append(e); e.style.all = 'initial'; return props.map(p => getComputedStyle(e).getPropertyValue(p)); }, cases.map(c => c[3]));
  const sizes = [];
  for (const row of boxes) {
    const [a, t, b] = row.split('|');
    await page.setContent('<!doctype html>' + styles.map(c => `${a}<svg ${t} style="${c}"></svg>${b}`).join(''));
    sizes.push(await page.evaluate(() => [...document.querySelectorAll('svg')].map(e => { const r = e.getBoundingClientRect(); return r.width + 'x' + r.height; }).join(' ')));
  }
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('engine/page/svg_style_data_tests.blood', `/// Chromium ${version}'s computed styles for SVG attributes, generated by tools/svg-style-oracle.js. Do not edit.
namespace nt.page

priv const SVG_PAGE: str = ${quote(html)}

/// One property of each child of the \`svg\`: its initial value, and what \`getComputedStyle\` says.
priv const SVG_STYLES: [(str, str, str, str); ${cases.length}] = [
${cases.map((c, i) => `    (${quote(`<${c[0]} ${c[1]}="${c[2]}">`)}, ${quote(c[3])}, ${quote(initial[i])}, ${quote(got[i])})`).join('\n')}
]

/// What each of the \`svg\` elements of a row has for \`style\`.
priv const SVG_CSS: [str; ${styles.length}] = [${styles.map(quote).join(', ')}]
/// What goes before an \`svg\`, its attributes and what goes behind it, then its size with each style.
priv const SVG_SIZES: [(str, str); ${boxes.length}] = [
${boxes.map((b, i) => `    (${quote(b)}, ${quote(sizes[i])})`).join('\n')}
]
`);
})();
