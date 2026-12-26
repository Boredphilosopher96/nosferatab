// Compares computed styles with the pinned Chromium, for every property and many values.
//
//   node tools/css-random.mjs single [FILTER]        each property with each value that Chromium takes
//   node tools/css-random.mjs random SEED [PAGES]    random declarations on three nested elements
//   node tools/css-random.mjs pages URL...           whole pages
//   node tools/css-random.mjs sheets FILE...         elements made up to match each selector of a style sheet
//
// Options in the environment: BROWSER (out/nosferatab), CHROMIUM (what `harness.mjs fetch` downloads),
// ALWAYS=zoom gives every random case that property too, WIDTH (1280) of the window, OUT (/tmp/css-random).
// Prints the properties that differ, most frequent first, with examples.
import { execFile } from 'node:child_process';
import { createRequire } from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
import { compareStyles, compareGeometry } from '../harness/runner/lib/compare.mjs';

const { launch } = createRequire(import.meta.url)('./pinned.js');
const [mode = 'single', arg = '', count = '20'] = process.argv.slice(2);
const OUT = process.env.OUT ?? '/tmp/css-random';
const BROWSER = path.resolve(process.env.BROWSER ?? 'out/nosferatab');
const SNAPSHOT = fs.readFileSync('harness/runner/lib/snapshot.js', 'utf8');
// Chromium's fonts differ between systems. `ex` and `ch` are left out, since only Linux rounds them.
const FONT = 'file://' + path.resolve('harness/fixtures/assets/fonts/inter-400.woff2');
const VIEW = { width: Number(process.env.WIDTH ?? 1280), height: 720 };
fs.rmSync(OUT, { recursive: true, force: true });
fs.mkdirSync(OUT, { recursive: true });

let state = (parseInt(arg, 10) || 1) >>> 0;
const random = () => {
  state = (state + 0x6d2b79f5) >>> 0;
  let t = Math.imul(state ^ (state >>> 15), 1 | state);
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
};
const pick = (list) => list[Math.floor(random() * list.length)];

// Values

const keywords = [...new Set(fs.readFileSync('engine/css/kw.blood', 'utf8').match(/pub const [A-Z0-9_]+(?=: u16)/g)
  .map((l) => l.slice(10).toLowerCase().replaceAll('_', '-')))].flatMap((k) => k.startsWith('webkit-') ? ['-' + k] : [k]);
const colors = ['red', 'transparent', 'currentcolor', '#12345678', 'rgb(1 2 3 / 0.5)', 'hsl(120 50% 40%)', 'oklch(0.6 0.1 30)', 'color(display-p3 1 0.5 0)',
  'color-mix(in oklab, red 30%, blue)', 'canvastext', 'light-dark(#123, #456)'];
const generic = ['0', '1', '2', '-1', '3.5', '0.25', '700', '0px', '1px', '-3px', '12.34px', '2em', '1.5rem', '10%', '-20%', '150%', '5vw', '1lh',
  'calc(10% + 3px)', 'calc(1em - 20px)', 'min(10px, 5%)', 'clamp(1px, 2em, 40px)', '10deg', '0.25turn', '100ms', '-1s', '2fr', '1 / 2', '16 / 9', '"text"', '"a" 1',
  'foo', '--foo', 'foo, bar', 'url(a.png)', 'url(#a)', '1px 2px', '3px 4px 5px', '1px 2px 3px 4px', '10% 20%', 'left top', 'right 10px bottom 20%', 'center', '0 0',
  '1 1 0', 'span 2', '2 / span 3', 'foo 2', '1px solid red', 'thick double', '2px 3px 4px 5px red', 'inset 1px 2px blue, 3px 4px', '1px 2px 3px red',
  'linear-gradient(red, blue)', 'linear-gradient(to right, red 10%, 20%, blue)', 'radial-gradient(circle at 10px 20%, red, blue)', 'conic-gradient(from 45deg, red, blue)',
  'url(a.png), linear-gradient(red, blue)', 'image-set(url(a.png) 1x, url(b.png) 2x)', 'translate(10px, 20%)', 'rotate(45deg) scale(2)', 'matrix(1, 0, 0, 1, 5, 6)',
  'translate3d(1px, 2px, 3px)', 'perspective(100px)', 'blur(2px)', 'drop-shadow(1px 2px 3px red) opacity(50%)', 'circle(50%)', 'inset(1px 2% round 3px)',
  'polygon(0 0, 100% 0, 50% 100%)', 'path("M0 0L10 10")', 'cubic-bezier(0.1, 0.2, 0.3, 1)', 'steps(3, start)', 'linear(0, 0.5 20%, 1)', 'ease, linear', '1s, 200ms',
  'counter(foo)', 'counters(foo, ".") "x"', 'attr(title)', 'open-quote', '"\\ab" "\\bb"', 'foo 1 bar 2', 'reversed(foo)', 'under left', 'dot', 'filled circle', '"x"',
  '100px 1fr', 'repeat(2, 1fr)', 'repeat(auto-fill, 50px)', '[a] 10px [b c] minmax(10px, 1fr)', 'fit-content(20%)', '"a b" "c d"', 'row dense', 'auto 100px', '100px auto',
  'size', 'inline-size layout', 'foo / inline-size', 'layout paint', 'pan-x pan-y', 'x mandatory', 'start end', 'x proximity', 'scroll()', 'view()', 'opacity 1s ease 100ms',
  'all 0s', 'foo 1s infinite alternate', 'width, height', '"liga" 0', '"wght" 400', '"liga", "kern" 2', 'small-caps', 'italic bold 12px/2 serif', 'Arial, "Foo Bar", serif',
  'oblique 10deg', '80%', 'underline dotted red', 'underline overline', 'from-font', 'under', 'hanging 2em', 'each-line 10px', 'first last', 'safe center', 'last baseline',
  'space-between', 'legacy left', '3 100px', 'auto 3', 'all', 'none 10px', '10px 20px 30px', '50% 50% 5px', '1 1 1 90deg', 'x 45deg', '1 2', '2 3 4', 'ray(45deg)',
  '5 3', '5px, 3px', '10 20% fill', '30%', 'stretch round', 'cover, contain', 'repeat-x', 'no-repeat, space', 'text', 'light dark', 'only light', 'red blue',
  '10 5 3', 'auto none', '"-"', '6 3 2', 'fill markers', 'normal 500', 'strict', 'contents, scroll-position', 'recto', 'avoid-page', 'from-image', 'squircle', 'superellipse(2)',
  'inherit', 'initial', 'unset', 'revert'];
const corpus = {};
for (const file of ['tools/css-golden.txt', 'tools/css-computed.txt']) {
  for (const line of fs.readFileSync(file, 'utf8').split('\n')) {
    const at = line.indexOf('|');
    if (at > 0 && !line.startsWith('#') && !line.includes(';')) (corpus[line.slice(0, at)] ??= []).push(line.slice(at + 1));
  }
}
const names = fs.readFileSync('engine/css/prop.blood', 'utf8').match(/pub const [A-Z0-9_]+(?=: u16)/g)
  .map((l) => l.slice(10).toLowerCase().replaceAll('_', '-')).map((k) => /^webkit-/.test(k) ? '-' + k : k);

// Pages

const escape = (s) => s.replaceAll('&', '&amp;').replaceAll('"', '&quot;');
const html = (cases) => `<!doctype html><meta charset=utf-8><style>@font-face { font-family: Inter; src: url(${FONT}) } html { font-family: Inter }\nsection { position: relative; width: 400px; height: 100px; overflow: hidden }</style><body>` +
  cases.map((c) => `<section style="${escape(c[0] ?? '')}"><div title=t style="${escape(c[1])}">Some text<b style="${escape(c[2] ?? '')}">bold</b></div></section>`).join('\n');

const browser = await launch();
const accepted = async () => {
  const page = await browser.newPage();
  const lists = await page.evaluate(([names, keywords, colors, generic, corpus]) => {
    const out = {};
    for (const name of names) {
      const test = (v) => CSS.supports(name, v);
      if (!test('inherit')) continue;
      const own = (corpus[name] ?? []).filter(test);
      const isColor = test('red');
      const words = keywords.filter((k) => test(k) && !(isColor && CSS.supports('color', k)));
      // A property that takes any name takes every keyword too.
      out[name] = [...new Set([...own, ...(words.length > 150 ? words.slice(0, 10) : words), ...(isColor ? colors.filter(test) : []), ...generic.filter(test)])];
    }
    return out;
  }, [names, keywords, colors, generic, corpus]);
  await page.close();
  return lists;
};
const lists = await accepted();

let pages = mode === 'pages' ? process.argv.slice(3) : [];
// Elements that match a selector, one inside the other or side by side, as its combinators ask.
const elements = (selector) => {
  const parts = selector.replace(/::?[a-z-]+(\((?:[^()]|\([^()]*\))*\))?/g, '').replace(/\s*([>+~])\s*/g, ' $1 ').trim().split(/\s+/);
  let open = '', close = '', last = '';
  const flush = (beside) => {
    if (!last) return;
    const tag = /^<([a-z0-9]+)/.exec(last)[1];
    const end = /^(input|img|hr|br|col|wbr)$/.test(tag) ? '' : `</${tag}>`;
    if (beside || !end) open += last + end; else { open += last; close = end + close; }
    last = '';
  };
  for (const part of parts) {
    if (part === '+' || part === '~') { flush(true); continue; }
    if (part === '>' || !part) continue;
    flush(false);
    const text = part.replace(/\\(.)/g, (_, c) => String.fromCharCode(0xe000 + c.charCodeAt(0)));
    const plain = (t) => t.replace(/[\ue000-\ue0ff]/g, (c) => String.fromCharCode(c.charCodeAt(0) - 0xe000));
    const tag = /^[a-z][a-z0-9]*/.exec(text)?.[0] ?? 'div';
    if (/^(html|head|body|script|style|link|meta|title|base|template|iframe|frame|frameset|object|embed|video|audio|noscript)$/.test(tag)) continue;
    const classes = [...text.matchAll(/\.([\w\-\u0080-\uffff]+)/g)].map((m) => plain(m[1]));
    const attrs = [...text.matchAll(/\[([\w-]+)(?:[~|^$*]?=["']?([^\]"']*)["']?(?: i)?)?\]/g)].filter((m) => !/^(class|style|src|href)$/.test(m[1])).map((m) => ` ${m[1]}="${escape(plain(m[2] ?? ''))}"`);
    last = `<${tag}${classes.length ? ` class="${escape(classes.join(' '))}"` : ''}${attrs.join('')}>`;
  }
  flush(false);
  return `${open}Some text${close}`;
};
const found = {};
if (mode === 'sheets') {
  for (const sheet of process.argv.slice(3)) {
    const page = await browser.newPage();
    await page.setContent('<style></style>');
    const selectors = await page.evaluate((css) => {
      document.querySelector('style').textContent = css;
      const all = new Set();
      const walk = (rules, up) => {
        for (const r of rules) {
          let own = up;
          if (r.selectorText) for (const s of own = r.selectorText.split(/,(?![^(]*\))/).flatMap((s) => up.map((u) => s.includes('&') ? s.replaceAll('&', u) : `${u} ${s}`))) all.add(s.trim());
          if (r.cssRules) walk(r.cssRules, own);
        }
      };
      walk(document.styleSheets[0].cssRules, ['']);
      return [...all];
    }, fs.readFileSync(sheet, 'utf8'));
    await page.close();
    const bodies = [...new Set(selectors.map(elements))];
    for (let i = 0; i < bodies.length; i += 200) {
      const file = path.join(OUT, `${path.basename(sheet)}-${i}.html`);
      fs.writeFileSync(file, `<!doctype html><meta charset=utf-8><link rel=stylesheet href="${path.resolve(sheet)}"><body>\n${bodies.slice(i, i + 200).map((b) => `<section>${b}</section>`).join('\n')}`);
      found[`file://${file}`] = bodies.slice(i, i + 200);
      pages.push(`file://${file}`);
    }
  }
  console.log(`${pages.length} pages`);
}
const cut = (cases, size) => { for (let i = 0; i < cases.length; i += size) pages.push(cases.slice(i, i + size)); };
if (mode === 'single') {
  const all = [];
  for (const name in lists) if (name.includes(arg)) for (const v of lists[name]) all.push([null, `${name}: ${v}`]);
  console.log(`${all.length} declarations of ${Object.keys(lists).length} properties`);
  cut(all, 200);
} else if (mode === 'random') {
  const known = Object.keys(lists);
  const some = (most) => Array.from({ length: Math.floor(random() * most) + 1 }, () => { const n = pick(known); return `${n}: ${pick(lists[n])}`; }).join('; ');
  const always = known.filter((n) => n === process.env.ALWAYS).map((n) => () => `${n}: ${pick(lists[n])}; `)[0] ?? (() => '');
  cut(Array.from({ length: Number(count) * 200 }, () => [always() + some(3), always() + some(6), some(3)]), 200);
}

// Both browsers

const run = (file, args) => new Promise((done) => execFile(file, args, { timeout: 60000, maxBuffer: 1 << 26 }, (error, out, err) => done(error ? `${error.signal ?? error.code} ${err.slice(-300)}` : '')));
const table = {};
const isPages = mode === 'pages' || mode === 'sheets';
let values = 0, wrong = 0, bad = 0;
const visit = async (cases, i) => {
  const dir = path.join(OUT, String(i));
  fs.mkdirSync(dir);
  const isPage = typeof cases === 'string';
  const file = isPage ? cases : path.join(dir, 'page.html');
  if (!isPage) fs.writeFileSync(file, html(cases));
  const page = await browser.newPage({ viewport: VIEW });
  try { await page.goto(isPage ? file : 'file://' + file, { waitUntil: isPage ? 'networkidle' : 'load' }); } catch (e) {
    bad++;
    console.log(`page ${file}: Chromium: ${e.message.split('\n')[0]}`);
    return;
  }
  await page.evaluate(() => document.fonts.ready);
  const [ref, error] = await Promise.all([page.evaluate(SNAPSHOT), run(BROWSER, ['capture', file, '--out', dir, '--viewport', `${VIEW.width}x${VIEW.height}`, ...(isPage ? ['--wait', 'idle'] : [])])]);
  await page.close();
  if (!fs.existsSync(path.join(dir, 'styles.json'))) { bad++; console.log(`page ${file}: ${error}`); return; }
  const act = JSON.parse(fs.readFileSync(path.join(dir, 'styles.json'), 'utf8'));
  // The initial font is Times on the Mac, and has a longer name on Linux.
  for (const e of [ref, { styles: act }].flatMap((x) => [x.styles.defaults, ...x.styles.elements.map((y) => y.style)])) {
    if (e['font-family'] === '"Times New Roman"') e['font-family'] = 'Times';
  }
  const geometry = compareGeometry(ref.geometry, JSON.parse(fs.readFileSync(path.join(dir, 'geometry.json'), 'utf8')));
  const result = compareStyles(ref.styles, act, geometry);
  values += result.elements * Object.keys(ref.styles.defaults).length;
  for (const d of result.diffs) {
    // The snapshot of Chromium asks for markers of `list-item` alone, not of `inline list-item`.
    if (d.kind === 'extra' && d.path.endsWith('::marker')) continue;
    const at = /section\[(\d+)\](.*)/.exec(d.path);
    const c = !isPage && at ? cases[at[1] - 1] : ['', `${isPage ? path.basename(file) : ''} ${(at && found[file]?.[at[1] - 1]) ?? ''} ${d.path}`];
    const where = !at || !at[2] ? 'section' : at[2].includes('>b') ? 'b' : 'div';
    for (const name in d.props ?? { [d.kind]: { expected: d.path, actual: '' } }) {
      wrong++;
      const { expected, actual } = (d.props ?? { [d.kind]: { expected: d.path, actual: '' } })[name];
      (table[name] ??= []).push({ on: where, style: mode === 'single' ? c[1] : c.map((x) => x ?? '').join(' > '), expected, actual });
    }
  }
};
let next = 0;
await Promise.all(Array.from({ length: 3 }, async () => { while (next < pages.length) { const i = next++; await visit(pages[i], i); } }));
await browser.close();
const sorted = Object.entries(table).sort((a, b) => b[1].length - a[1].length);
fs.writeFileSync(path.join(OUT, 'differences.json'), JSON.stringify(Object.fromEntries(sorted), null, 1));
console.log(`${values} values compared, ${wrong} differ, ${bad} pages failed`);
for (const [name, list] of sorted.slice(0, 80)) {
  console.log(`${String(list.length).padStart(5)} ${name}`);
  const seen = new Set();
  for (const d of list) {
    const key = isPages ? `${d.expected} ${d.actual}` : mode === 'single' ? d.style.split(':')[0] : d.style;
    if (seen.has(key) || seen.size >= 4) continue;
    seen.add(key);
    console.log(`        ${d.on} { ${d.style} }  want ${d.expected}  got ${d.actual}`.slice(0, 460));
  }
}
