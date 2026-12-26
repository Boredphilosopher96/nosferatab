// Asks real Chromium what it makes of SVG attributes, and writes its answers as Blood tests.
// Run from the repository root, with Playwright installed: node tools/svg-oracle.js
const { chromium } = require('playwright');
const fs = require('fs');
const paths = [
  'M1 2L3 4', 'm1 2 3 4z l5 6', 'M1 2L3 4X9 9', 'M1,2,3,4,5', 'M1 2h3v4s1 2 3 4t5 6', 'M.1.2-3e2,4', 'M 1 2 L 3 .', 'L1 2', '',
  'M10 10a5 5 0 1110 0', 'M10 10a5 5 0 1010 0', 'M0 0A30 20 30 0 1 40 50', 'M0 0A30 20 30 1 0 40 50', 'M0 0A1 1 0 0 1 40 50', 'M0 0A0 5 0 0 1 40 50',
  'M5 5A10 10 0 1 1 5 5', 'M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm0 18c-4.41 0-8-3.59-8-8s3.59-8 8-8 8 3.59 8 8-3.59 8-8 8z',
  'M10 80 C 40 10, 65 10, 95 80 S 150 150, 180 80', 'M10 80 Q 52.5 10, 95 80 T 180 80', 'M0 0Q10 100 20 0T40 0T60 0', 'M0 0T10 10 20 0', 'M0 0S10 10 20 0',
  'M0 0C100 0 -80 10 20 10', 'M0 0 10 10M50 50', 'M50 50', 'M0 0L10 10M50 50zL3 3', 'M1 1zM2 2zz', 'M0 0H10,20,30V5 6', 'M0 0a10 10 0 01.5.5', 'M0 0a10 10 0 1 1 5', 'M0 0a10,10,0,2,1,5,5',
  'M1 1,', 'M1 1,,2 2', ',M1 1', 'M1 1 L', 'M1 1 L 5,5,', 'M 1 1 l 1e1 1E+1 1e-1 2', 'M1 1L5em 5', 'M+1-1+2-2', 'M0 0L1..5', 'M0 0L1.5.5.5-.5', 'M0 0z1 1', 'M6 18L18 6M6 6l12 12',
  'M100000 0A100000 100000 0 0 1 0 100000', 'M0 0A-5 -8 0 0 1 9 9', 'M0 0A5 8 400 0 1 9 9', 'M0 0L99999999999999999999999999999999999999999 1', 'M1 1L1e39 2', 'M0 0C1 2 3 4 5 6 7 8 9', 'M\n1\t2\fL3\r4',
];
// Arcs of every kind: turned, too small to reach, half ellipses, both flags.
let seed = 12345;
const next = n => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648 * n;
for (let i = 0; i < 60; i++) {
  const n = () => +next(i % 3 ? 50 : 9).toFixed(i % 4);
  paths.push(`M${n()} ${n()}A${n()} ${n()} ${i % 2 ? Math.floor(next(400)) : 0} ${i >> 1 & 1} ${i >> 2 & 1} ${n()} ${n()}`);
}
const lists = ['0.1 .3, 1234.5678 16777217, 1e-3 1e-38 3.3333333333 7.77 0.7 1e1 -0.6 +4 1.1e+2 9999999.9', '1 2 3', '1 2,', '1,,2 3 4', '1 2 a', '1 2 3 4e40 5 6', '', ' 5 6 ', '1-2-3-4', '1.2.3.4.5'];
const transforms = [
  'translate(10)', 'translate(10,20)', 'translate(10 20 30)', 'rotate(30 5 6)', 'rotate(30)', 'rotate(90)', 'rotate(30,5)', 'skewX(20) scale(2)', 'skewY(-30)', 'matrix(1 2 3 4 5 6)', 'matrix(1,2,3)',
  'translate(1,2)rotate(5),scale(2,3)', 'translate(1 2) foo(3)', 'scale(2', 'translate( 1px )', '  translate(3 4)  ,', 'rotate(45deg)', 'scale(0)', '', ' ', ',scale(2)', 'scale(2),,scale(3)', 'scale (2)', 'Scale(2)', 'scale(2,)', 'scale()',
  'scale( 2 , 3 )', 'translate(1.1 2.2) scale(.3333) rotate(-7.7)', 'skewX(45)skewY(45)', 'translate(1e400)', 'scale(2)x', 'rotate(0.1 1000 1000)',
];
const boxes = [
  ['0 0 24 24', ''], ['0 0 24 12', ''], ['10 5 24 12', 'xMinYMin'], ['0 0 24 12', 'xMaxYMax meet'], ['0 0 24 12', 'xMidYMid slice'], ['0 0 24 12', 'xMinYMax slice'], ['0 0 24 12', 'xMaxYMin slice'], ['0 0 24 12', 'none'],
  ['3 4 5 6', 'none slice'], ['0 0 24 12', 'bogus'], ['0 0 24 12', 'xMidYMid foo'], ['0 0 24 12', 'defer xMinYMin'], ['0,0,24,12', ''], ['0 0 -1 5', ''], ['0 0 0 5', ''], [' 1 2 3 4 ', ''], ['1 2 3 4 5', ''], ['1 2 3', ''], ['', ''],
  ['-7.3 8.1 33.3 91.7', 'xMaxYMid'], ['-7.3 8.1 133.3 91.7', 'xMaxYMax slice'], ['0 0 100 70', 'xMaxYMax slice'], ['0 0 24 24', ' xMinYMin  meet '], ['0 0 24 24', 'xminymin'], ['1,2,3,4,', ''], ['0 0 1e1 1e1', ''],
];
const quote = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\t/g, '\\t').replace(/\r/g, '\\r').replace(/\f/g, '\\u{c}') + '"';
const float = v => { const s = String(v); return /[.e]/.test(s) ? s.replace(/^(-?\d+)e/, '$1.0e') : s + '.0'; };
(async () => {
  // The pinned Chromium. Playwright's own is older.
  const { fetchChromium } = await import('../harness/runner/lib/chromium.mjs');
  const browser = await chromium.launch({ executablePath: await fetchChromium('chrome-headless-shell') });
  const page = await browser.newPage();
  await page.setContent('<svg id=s width=200 height=200></svg>');
  const got = await page.evaluate(([paths, lists, transforms, boxes]) => {
    const make = (tag, set) => {
      const e = document.createElementNS('http://www.w3.org/2000/svg', tag);
      for (const k in set) e.setAttribute(k, set[k]);
      document.getElementById('s').append(e);
      return e;
    };
    const box = e => { const b = e.getBBox(); return [b.x, b.y, b.x + b.width, b.y + b.height]; };
    const six = m => [m.a, m.b, m.c, m.d, m.e, m.f];
    return {
      paths: paths.map(d => box(make('path', { d }))),
      lists: lists.map(points => [...make('polyline', { points }).points].flatMap(p => [p.x, p.y])),
      transforms: transforms.map(transform => { const l = make('g', { transform }).transform.baseVal; const m = l.consolidate(); return m ? six(m.matrix) : null; }),
      boxes: boxes.map(([viewBox, preserveAspectRatio]) => {
        const e = make('svg', { width: 100, height: 70, viewBox, preserveAspectRatio });
        const g = document.createElementNS('http://www.w3.org/2000/svg', 'g');
        e.append(g);
        return six(g.getCTM());
      }),
    };
  }, [paths, lists, transforms, boxes]);
  const version = browser.version();
  await browser.close();
  const list = v => '[' + v.map(float).join(', ') + ']';
  const table = (name, type, rows) => `priv const ${name}: [${type}; ${rows.length}] = [\n${rows.map(r => '    ' + r).join('\n')}\n]\n`;
  const text = [
    `/// Chromium ${version}'s answers, generated by tools/svg-oracle.js. Do not edit.\nnamespace nt.svg\n`,
    '/// Path data and the edges of its `getBBox()`: left, top, right, bottom.',
    table('PATH_CASES', '(str, [f64; 4])', paths.map((d, i) => `(${quote(d)}, ${list(got.paths[i])})`)),
    '/// `points`, and the coordinates read from it. The rest are 0.',
    table('POINT_CASES', '(str, u64, [f64; 14])', lists.map((d, i) => `(${quote(d)}, ${got.lists[i].length}, ${list([...got.lists[i], ...Array(14 - got.lists[i].length).fill(0)])})`)),
    '/// `transform`, whether it has any effect, and its matrix.',
    table('TRANSFORM_CASES', '(str, bool, [f64; 6])', transforms.map((d, i) => `(${quote(d)}, ${!!got.transforms[i]}, ${list(got.transforms[i] || [1, 0, 0, 1, 0, 0])})`)),
    '/// `viewBox` and `preserveAspectRatio` on an element of 100 by 70, and the matrix for its content.',
    table('BOX_CASES', '(str, str, [f64; 6])', boxes.map((d, i) => `(${quote(d[0])}, ${quote(d[1])}, ${list(got.boxes[i])})`)),
  ];
  fs.writeFileSync('engine/svg/chromium_data_tests.blood', text.join('\n'));
})();
