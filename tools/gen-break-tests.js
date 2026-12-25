// Writes engine/text/breaks_cases.blood: where the pinned Chromium breaks lines, for
// engine/text/breaks_tests.blood. Run from the repository root with Playwright installed:
//
//   node tools/gen-break-tests.js <path to chrome-headless-shell 161.0.8219.4> [random cases] [seed]
//
// Each case is laid out at zero width, so that every opportunity is taken. Any system gives the same
// answer: fonts don't matter. ICU's own opportunities, which the engine gets from its Shaper, come from
// Chromium's copy of ICU too.
const { chromium } = require('playwright');
const fs = require('fs');

const [exe, count = '300', seedArg = '1'] = process.argv.slice(2);
let seed = Number(seedArg);
const rand = n => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return (seed >>> 8) % n; };

const STYLES = [
  ['normal', ''],
  ['break_all', 'word-break:break-all'],
  ['keep_all', 'word-break:keep-all'],
  ['anywhere', 'line-break:anywhere'],
  ['every_space', 'white-space:break-spaces'],
  ['no_hyphens', 'hyphens:none'],
  ['loose_all', 'line-break:loose;word-break:break-all'],
  // Stands in for ICU's loose opportunities, which no script can ask for.
  ['loose', 'line-break:loose'],
];
const TEXTS = [
  'The quick brown fox, (jumps) over: the lazy-dog!', 'https://example.com/a/b?c=d&e=f#g-h', 'ABCD-1234 -5 1234-5678 a-b --x',
  'what?no "quoted"? \'x\' $100 50% 1,000.50 a/b/c', 'foo(bar)[baz]{qux}<tag>', 'caf\u00e9 na\u00efve \u00abmot\u00bb \u00bfqu\u00e9? \u00a35 \u00a9 2026',
  'don\u2019t \u201cquote\u201d it\u2019s\u2014dash\u2013en\u2026', 'soft\u00adhyphen\u00adation non\u00a0breaking', '\u4e2d\u6587\u6587\u672c\uff0c\u6807\u70b9\u3002\u201c\u5f15\u53f7\u201d',
  '\u65e5\u672c\u8a9e\u306e\u30c6\u30ad\u30b9\u30c8\u3001\u300c\u62ec\u5f27\u300d\u3067\u3059\u3002\u3063\u3083', '\ud55c\uad6d\uc5b4 \ud14d\uc2a4\ud2b8\uc785\ub2c8\ub2e4.', 'mixed\u4e2d\u6587text 123\u4e2d456',
  '\u{1f600}\u{1f468}\u200d\u{1f469}\u200d\u{1f467}\u{1f1fa}\u{1f1f8}\u{1f1eb}\u{1f1f7}ok\u2764\ufe0f', 'e\u0301a\u0308o\u0302 x\u0323y', '\u0939\u093f\u0928\u094d\u0926\u0940 \u092a\u093e\u0928\u0940',
  '\u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd', '\u0645\u0631\u062d\u0628\u0627 \u0628\u0627\u0644\u0639\u0627\u0644\u0645', 'a\tb  c   d', '\u3000ideographic\u3000space',
];
const POOLS = [
  [...'abcXYZ019 -?!.,:;/()[]{}<>$%\'"+=*&|@~_'], [...'\u00e9\u00df\u00ab\u00bb\u00a1\u00bf\u00a0\u00ad\u00b7\u00d7\u00b0\u00b4\u00a7 a1'],
  [...'\u4e2d\u6587\u3001\u3002\u300c\u300d\uff08\uff09\uff01\u30fc\u3063\u30a2\u3042\ud55c\uae00\u3005\uff05\uffe5'], [...'\u2010\u2013\u2014\u2018\u2019\u201c\u201d\u2026\u2030\u20ac\u2122\u00ad '],
  ['\u{1f600}', '\u{1f44d}', '\u{1f3fd}', '\u200d', '\ufe0f', '\u{1f1e6}', '\u{1f1e7}', '\u2764', '\u0301', 'a', '\u{20000}'],
  [...'\u0915\u0937\u0930\u05d0\u05d1\u0628\u0627\u0660\u0661 '],
];

function cases() {
  const out = [...TEXTS];
  for (let i = 0; i < Number(count); i++) {
    const a = POOLS[rand(POOLS.length)], b = POOLS[rand(POOLS.length)];
    let s = '';
    for (let n = 3 + rand(12); n > 0; n--) { const p = rand(3) ? a : b; s += p[rand(p.length)]; }
    s = s.replace(/^[\s\u3000]+|[\s\u3000]+$/g, '');
    // Invisible characters next to spaces and ends have no box that tells their line.
    if (/[\u00ad\u200d]([\s\u3000\u00ad]|$)|[\s\u3000]\u00ad|[^\u2764]\ufe0f|\s[\u0301\u200d]/.test(s)) continue;
    // `break-all` starts looking from the end of the shaped cluster, which these make unusual.
    if (/[\u0900-\u097f]\u0301|\u{1f3fd}\u{1f3fd}/u.test(s)) continue;
    // Right-to-left lines with a visible soft hyphen report boxes on the wrong line.
    if (/\u00ad/.test(s) && /[\u0590-\u08ff]/.test(s)) continue;
    if (s) out.push(s);
  }
  return out;
}

(async () => {
  const browser = await chromium.launch({ executablePath: exe });
  const page = await browser.newPage();
  await page.setContent('<!doctype html><meta charset=utf-8><div id=d lang=en style="width:0;font:10px sans-serif;line-height:60px;white-space:pre-wrap"></div>');
  const rows = await page.evaluate(({ texts, styles }) => {
    const d = document.getElementById('d'), base = d.style.cssText, enc = new TextEncoder(), rows = [];
    const byte = (s, i) => enc.encode(s.slice(0, i)).length;
    for (const s of texts) {
      const it = new Intl.v8BreakIterator(['en'], { type: 'line' });
      const ask = t => { const at = []; it.adoptText(t); for (let p = it.next(); p !== -1; p = it.next()) at.push(byte(t, p)); return at; };
      const icu = ask(s), tails = [];
      // The engine asks again for a line that starts with one of these.
      for (const m of s.matchAll(/[-\p{M}\p{RI}\p{Pi}\p{Pf}"'\u2010\u2013\u200d]/gu)) if (m.index) tails.push({ at: byte(s, m.index), icu: ask(s.slice(m.index)) });
      const lines = styles.map(([, css]) => {
        d.style.cssText = base + ';' + css;
        d.textContent = s;
        const node = d.firstChild, top = d.getBoundingClientRect().top, r = document.createRange(), at = [];
        let line = 0;
        for (let i = 0; i < s.length;) {
          const n = s.codePointAt(i) > 0xffff ? 2 : 1;
          r.setStart(node, i); r.setEnd(node, i + n);
          // A character can report an empty box on the next line, and the hyphen of the line before.
          const box = [...r.getClientRects()].filter(b => b.width > 0).pop();
          if (box) {
            const l = Math.floor(((box.top + box.bottom) / 2 - top) / 60);
            if (l > line) { at.push(byte(s, i)); line = l; }
          }
          i += n;
        }
        return at;
      });
      rows.push({ s, icu, tails, lines });
    }
    return rows;
  }, { texts: cases(), styles: STYLES });
  const version = browser.version();
  await browser.close();
  const lit = s => '"' + [...s].map(c => c === '"' || c === '\\' || c === '$' ? (c === '$' ? '$$' : '\\' + c) : c >= ' ' && c <= '~' ? c : c === '\t' ? '\\t' : `\\u{${c.codePointAt(0).toString(16)}}`).join('') + '"';
  const src = [`/// Where Chromium ${version} breaks lines, written by tools/gen-break-tests.js. Do not edit.`, 'namespace nt.text', '',
    `/// Text, ICU's opportunities, the same for the tails the engine may ask about, then the line starts for: ${STYLES.map(s => s[0]).join(', ')}.`,
    'pub struct Tail { pub from: u64, pub icu: Vec<u64> }', 'pub struct BreakCase { pub text: str, pub icu: Vec<u64>, pub tails: Vec<Tail>, pub lines: Vec<Vec<u64>> }', '',
    'pub fn break_cases() -> Vec<BreakCase> {', '    let out: Vec<BreakCase> = []'];
  for (const r of rows) src.push(`    out.push(BreakCase { text: ${lit(r.s)}, icu: ${JSON.stringify(r.icu)}, tails: [${r.tails.map(t => `Tail { from: ${t.at}, icu: ${JSON.stringify(t.icu)} }`).join(', ')}], lines: ${JSON.stringify(r.lines)} })`);
  src.push('    out', '}');
  fs.writeFileSync('engine/text/breaks_cases.blood', src.join('\n') + '\n');
  console.log(`${rows.length} cases from ${version}`);
})();
