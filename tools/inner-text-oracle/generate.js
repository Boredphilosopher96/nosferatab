// Asks real Chromium for the innerText of every element of small pages and writes the answers as a
// Blood table, which engine/page/inner_text_tests.blood compares with ours. Run from the repository root:
//
//     NODE_PATH=$(npm root -g) node tools/inner-text-oracle/generate.js
const { chromium } = require('playwright');
const fs = require('fs');

const OUT = 'engine/page/inner_text_cases_tests.blood';
const pages = [
  // White space
  '<div>  a  b\n c </div>', '<div>a<span> b </span> c</div>', '<div>a <span> b</span></div>', '<div>a&nbsp; b</div>',
  '<pre>a  b\n\tc\n</pre>', '<div style="white-space:pre-line">a  b\n  c</div>', '<div style="white-space:pre-wrap"> a\n\n</div>',
  '<div style="width:20px">one two three</div>', '<textarea> x </textarea><input value=v>', '<div>a<!-- c -->b</div>', '<div> </div><div>a</div>',
  // Blocks
  'a<div>b</div>c', '<div>a</div><div>b</div>', '<p>a</p><p>b</p>', '<div>x<p>a</p>y</div>', '<div><div><div>a</div></div></div>b', '<h1>a</h1><ul><li>b<li>c</ul><ol><li>d</ol>',
  '<div><p></p></div>a<p></p>b', '<div>a</div><hr><div>b</div>', '<span>a<div>b</div>c</span>', '<div>a<div></div>b</div>',
  '<p>a<p style="display:inline">b</p>c', '<span style="display:block">a</span>b', '<div style="display:inline">a</div>b',
  '<dl><dt>a<dd>b<dt>c<dd>d</dl>', '<blockquote>a<p>b</p></blockquote>c',
  // Line breaks
  'a<br>b', 'a<br><br>b', '<div>a<br></div>b', '<br>a', 'a <br> b', 'a<wbr>b&shy;c', '<p>a<br></p><p>b</p>', '<div><br></div><div>a</div>', 'a<br style="display:none">b',
  // Inline boxes, floats and positioned boxes
  'a<span style="display:inline-block">b</span>c', 'a <span style="display:inline-block"> b <div>c</div></span> d', 'a<span style="float:left">b</span>c', 'a<span style="position:absolute">b</span>c',
  'a <button> b </button> c', 'a<img alt=x>b', 'a<span style="display:inline-flex"><i>b</i><i>c</i></span>d',
  '<div style="display:flex"><span>a</span><span>b</span> c </div>', '<div style="display:grid"><b>a</b> <b>b</b></div>', '<div style="display:flex">a<b>b</b>c</div>',
  // Tables
  '<table><tr><td>a<td>b<tr><td>c<td>d</table>e', '<table><caption>x</caption><thead><tr><th>a<th>b<tbody><tr><td>c<td>d<tfoot><tr><td>e</table>', '<table><tr><td>a<td><td>c</table>',
  '<table> <tr> <td> a </td> <td> <p>b</p> </td> </tr> </table>', '<table><tr><td>a<tbody></tbody></table>', '<table><tr><td>a<tr><tr><td>b</table>',
  '<div style="display:table"><div style="display:table-row"><div style="display:table-cell">a</div><div style="display:table-cell">b</div></div></div>',
  '<div style="display:table-cell">a</div><div style="display:table-cell">b</div>', '<div style="display:table-row">a</div>', '<table><tr><td>a<table><tr><td>b<td>c</table><td>d</table>',
  '<table style="display:inline-table"><tr><td>a<td>b</table>c', '<table><tr style="display:block"><td>a<td>b</table>', '<table><tr><td style="display:none">a<td>b<td style="display:none">c</table>',
  // Hidden content
  'a<span style="display:none">b</span>c', '<div style="display:none">a <p>b</p>  c</div>d', 'a<span style="visibility:hidden">b<i style="visibility:visible">c</i></span>d',
  '<div style="visibility:hidden">a<p>b</p></div>c', 'a<script>1</script><style>i{}</style><noscript>n</noscript>b', '<div hidden>a</div>b', '<div style="opacity:0">a</div>',
  '<div style="height:0;overflow:hidden">a</div>', '<div style="content-visibility:hidden">a<b>b</b></div>c', '<details><summary>a</summary>b<p>c</p></details>d',
  '<details open><summary>a</summary>b<p>c</p></details>d', '<details>b</details>c', '<div hidden=until-found>a</div>b', '<dialog>a</dialog>b', '<dialog open>a</dialog>b',
  'a<noscript style="display:block">Enable <b>JavaScript</b></noscript>b',
  // Contents
  '<div style="display:contents">a</div>b', '<div>a<span style="display:contents"> b </span>c</div>', '<p style="display:contents">a</p>b', '<div style="display:contents"><p>a</p><p>b</p></div>',
  // Transforms and generated text
  '<div style="text-transform:uppercase">stra\u00dfe <i>x</i></div>', '<div style="text-transform:capitalize">one two</div>', '<style>p::before{content:"x"}p::after{content:"y"}</style><p>a</p>',
  '<style>p::first-letter{font-size:2em}</style><p> "ab c</p>', '<style>p::first-letter{float:left}</style><p>ab c</p>d',
  // Options
  '<select><option>a<option> b  c </select>d', '<select><optgroup label=g><option>a<option>b</optgroup><option>c</select>', 'x<select multiple><option>a<option>b</select>y', 'a<option>b</option>c',
  '<select><option style="display:none">a<option label=l>b</select>', '<select><optgroup></optgroup></select>a', 'a<select></select>b', '<datalist><option>a</datalist>b',
  '<select size=3><option> a  b </option><optgroup label=g><option>c</select>',
  // Languages
  '<div dir=rtl>\u05d0 \u05d1 <b>c</b></div>', '<bdo dir=rtl>abc</bdo>d', '<div>\u4e2d\n\u6587</div>', '<ruby>a<rt>b</rt></ruby>c', 'a\u200b\nb',
  // Drawings
  'a<svg><text>b</text><text>c</text></svg>d', 'a<svg><g> <text> b  <tspan>x</tspan> <tspan> y</tspan> </text> </g><rect/><title>t</title></svg>d',
  '<svg><text>b</text></svg><svg><text>c</text></svg>', '<svg style="display:block"><text>b</text></svg>d', '<svg><text style="white-space:pre">a  b</text></svg>',
  '<svg><defs><text>q</text></defs><text style="display:none">h</text><text style="visibility:hidden">v</text><a href=x>z<text>k</text></a><style>x</style><desc>e</desc></svg>',
  // Whole parts of an app
  '<nav><a href=x>Home</a> <a href=y>Reports</a></nav><main><h2>Users</h2><div><span>Active</span><strong>1,204</strong></div></main>',
  '<button><span>Save</span>\n <span>all</span></button><label>Name <input></label>', '<div role=grid><div role=row style="display:flex"><div>a</div><div>b</div></div><div role=row style="display:flex"><div>c</div><div>d</div></div></div>',
];
const quoted = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\t/g, '\\t').replace(/\$/g, '$$$$')
  .replace(/[\u0080-\uffff]/g, c => '\\u{' + c.charCodeAt(0).toString(16) + '}') + '"';

(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const rows = [];
  for (const html of pages) {
    await page.setContent('<!doctype html><meta charset=utf-8><body>' + html);
    const all = await page.evaluate(() => [document.body, ...document.body.querySelectorAll('*')].filter(e => e.innerText !== undefined).map(e => JSON.stringify(e.innerText)).join(' '));
    rows.push(`    (${quoted(html)}, ${quoted(all)})`);
  }
  fs.writeFileSync(OUT, `/// The innerText of \`body\` and each element in it, as JSON, in Chromium ${browser.version()}. Generated by
/// tools/inner-text-oracle/generate.js. Do not edit.
namespace nt.page

const INNER_TEXTS: [(str, str); ${rows.length}] = [
${rows.join('\n')}
]
`);
  await browser.close();
})();
