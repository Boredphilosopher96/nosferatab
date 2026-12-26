// Asks real Chromium what scripts over the Web Animations API answer, and writes it as Blood data.
// Run from the repository root with Playwright's Chromium: node tools/motion-oracle/scripts-generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const scripts = require('./scripts.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n').replace(/\$/g, '$$$$') + '"';
const PAGE = '<!doctype html><style>@keyframes k{from{height:10px}to{height:110px}}#a{width:80px;height:5px}#a::before{content:"x"}#a.run{animation:k 200ms linear}#a.spin{animation:k 200ms linear infinite}#b{position:relative;left:0px;height:4px;transition:left 60s}</style><body><div><div id=a></div></div><div id=b></div>';
(async () => {
  const browser = await chromium.launch();
  const rows = await Promise.all(scripts.map(async source => {
    const page = await (await browser.newContext()).newPage();
    await page.setContent(PAGE);
    const answer = await page.evaluate(async source => {
      const frame = () => new Promise(done => requestAnimationFrame(done));
      const wait = ms => new Promise(done => setTimeout(done, ms));
      await frame();
      const run = Object.getPrototypeOf(async () => {}).constructor('a', 'b', 'frame', 'wait', source);
      return JSON.stringify(await run(document.getElementById('a'), document.getElementById('b'), frame, wait)
        .catch(e => 'threw ' + e), (k, v) => v === Infinity ? 'Infinity' : v && typeof v === 'object' && !Array.isArray(v) ? Object.fromEntries(Object.entries(v).sort()) : v);
    }, source);
    return [source, answer];
  }));
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('native/v8/motion_data_tests.blood', [
    `/// Chromium ${version}'s answers, written by tools/motion-oracle/scripts-generate.js. Do not edit.`,
    'namespace nt.v8', '',
    `priv const MOTION_PAGE: str = ${q(PAGE)}`,
    `/// A script and what it answers.`,
    `priv const MOTION_SCRIPTS: [(str, str); ${rows.length}] = [`, ...rows.map(([a, b]) => `    (${q(a)}, ${q(b)})`), ']', ''].join('\n'));
  for (const [a, b] of rows) console.log(b);
})();
