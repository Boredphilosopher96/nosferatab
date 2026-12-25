// Asks real Chromium which events transitions and animations send, and writes them as Blood data.
// Run from the repository root with Playwright's Chromium: node tools/motion-oracle/happenings-generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const scenes = require('./happenings.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\$/g, '$$$$') + '"';
(async () => {
  const browser = await chromium.launch();
  const rows = await Promise.all(scenes.map(async ({ html, steps }) => {
    const page = await (await browser.newContext()).newPage();
    await page.setContent('<!doctype html><body>' + html);
    return page.evaluate(async ({ html, steps }) => {
      const rows = ['=' + html];
      for (const kind of ['transition', 'animation']) {
        for (const what of ['run', 'start', 'iteration', 'end', 'cancel']) {
          addEventListener(kind + what, e => rows.push([e.type, e.target.id + e.pseudoElement, e.propertyName ?? e.animationName, Math.round(e.elapsedTime * 1000)].join('|')), true);
        }
      }
      const frame = () => new Promise(done => requestAnimationFrame(done));
      const wait = ms => new Promise(done => setTimeout(done, ms));
      await frame(); await frame();
      for (const step of steps) {
        const [id, name, value, ms] = Array.isArray(step) ? step : ['', '', '', step];
        rows.push('>' + [id, name, value, ms].join('|'));
        const e = id && document.getElementById(id);
        if (name === '-') {
          // Its events have nowhere to bubble to.
          for (const what of ['transitioncancel', 'animationcancel']) e.addEventListener(what, x => rows.push(['out ' + x.type, id, x.propertyName ?? x.animationName, Math.round(x.elapsedTime * 1000)].join('|')));
          e.remove();
        } else if (name === '?') { e.className = value; e.offsetWidth; } else if (id) e.setAttribute(name, value);
        if (ms) await wait(ms);
      }
      return rows;
    }, { html, steps });
  }));
  const version = browser.version();
  await browser.close();
  const all = rows.flat();
  fs.writeFileSync('engine/page/happening_data_tests.blood', [
    `/// Chromium ${version}'s events, written by tools/motion-oracle/happenings-generate.js. Do not edit.`,
    '/// A row with `=` is a page. One with `>` changes an attribute and lets so many ms pass, and the rows',
    '/// after it are the events in that time, with the elapsed time in ms.',
    'namespace nt.page', '',
    `priv const EVENTS: [str; ${all.length}] = [`, ...all.map(s => '    ' + q(s)), ']', ''].join('\n'));
  console.log(version, all.length);
})();
