// Asks real Chromium how values mix and how easing curves run, and writes the answers as Blood data.
// Run from the repository root with Playwright's Chromium: node tools/motion-oracle/generate.js
const { chromium } = require('playwright');
const fs = require('fs');
const pairs = require('./pairs.js');
const scenes = require('./scenes.js');
const q = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\$/g, '$$$$') + '"';
(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage();
  await page.setContent('<!doctype html><div><p id=a>x</div>');
  const mixes = await page.evaluate(pairs => {
    const a = document.getElementById('a');
    // Widths count only with a style, and percentages of transforms refer to a box of 100px.
    a.style.cssText = 'width:100px;height:100px;margin:0;border:0 solid;outline:0 solid;font-size:16px;color:rgb(0,128,0)';
    const camel = p => p.replace(/^-/, '').replace(/-(.)/g, (m, x) => x.toUpperCase());
    const rows = [];
    for (const [prop, from, to] of pairs) {
      for (const t of [-0.5, 0, 0.3, 0.5, 1, 1.5]) {
        const x = a.animate([{ [camel(prop)]: from, easing: `linear(${t}, ${t})` }, { [camel(prop)]: to }], { duration: 1000, fill: 'both' });
        x.pause();
        x.currentTime = 500;
        rows.push([prop, from, to, t, getComputedStyle(a).getPropertyValue(prop)].join('|'));
        x.cancel();
      }
    }
    return rows;
  }, pairs);
  const curves = await page.evaluate(() => {
    const a = document.getElementById('a');
    const rows = [];
    for (const easing of ['linear', 'ease', 'ease-in', 'ease-out', 'ease-in-out', 'step-start', 'step-end', 'cubic-bezier(.5,-1,.5,2)',
      'cubic-bezier(0,0,1,1)', 'cubic-bezier(1,0,0,1)', 'cubic-bezier(0,1,1,0)', 'steps(3, jump-start)', 'steps(3, jump-both)', 'steps(4, jump-none)',
      'steps(5)', 'linear(0, 0.5 20%, 1)', 'linear(0, 0.2, 0.9 50% 60%, 1)', 'linear(0 20%, 2 10%, 1)']) {
      const row = [];
      for (const x of [0, 0.1, 0.25, 0.5, 0.75, 0.9, 1]) {
        const m = a.animate([], { duration: 1000, fill: 'both', easing });
        m.pause();
        m.currentTime = x * 1000;
        row.push(m.effect.getComputedTiming().progress);
        m.cancel();
      }
      rows.push(easing + '|' + row.join('|'));
    }
    return rows;
  });
  const played = [];
  for (const scene of scenes) {
    await page.setContent('<!doctype html><body>' + scene.html);
    played.push(...await page.evaluate(({ html, watch, steps }) => {
      const rows = ['=' + html];
      const look = () => watch.map(([who, props]) => {
        const [id, pseudo] = who.split('::');
        const style = getComputedStyle(document.getElementById(id), pseudo && '::' + pseudo);
        return who + '|' + props.split(' ').map(p => p + ': ' + style.getPropertyValue(p)).join('; ');
      });
      // Real time must not count, so every animation is stopped as soon as it is there.
      const all = () => { look(); const list = document.getAnimations(); for (const a of list) a.pause(); return list; };
      const known = new Set(all());
      for (const a of known) a.currentTime = 0;
      for (const step of steps) {
        if (Array.isArray(step)) {
          rows.push('>' + step.join('|'));
          document.getElementById(step[0]).setAttribute(step[1], step[2]);
        } else {
          rows.push('>' + step);
          for (const a of all()) a.currentTime += step;
        }
        for (const a of all()) if (!known.has(a)) { known.add(a); a.currentTime = 0; }
        rows.push(...look());
      }
      return rows;
    }, scene));
  }
  const version = browser.version();
  await browser.close();
  fs.writeFileSync('engine/style/motion_data_tests.blood', [
    `/// Chromium ${version}'s answers, written by tools/motion-oracle/generate.js. Do not edit.`,
    'namespace nt.style', '',
    '/// Property, one value, the other, how far between them, and what lies there.',
    `priv const MIXES: [str; ${mixes.length}] = [`, ...mixes.map(s => '    ' + q(s)), ']', '',
    '/// An easing and its results at 0, 0.1, 0.25, 0.5, 0.75, 0.9 and 1.',
    `priv const CURVES: [str; ${curves.length}] = [`, ...curves.map(s => '    ' + q(s)), ']', ''].join('\n'));
  fs.writeFileSync('engine/page/motion_data_tests.blood', [
    `/// Chromium ${version}'s styles in motion, written by tools/motion-oracle/generate.js. Do not edit.`,
    '/// A row with `=` is a page. One with `>` moves the time by so many ms or sets an attribute, and the',
    '/// rows after it say what the styles are then.',
    'namespace nt.page', '',
    `priv const SCENES: [str; ${played.length}] = [`, ...played.map(s => '    ' + q(s)), ']', ''].join('\n'));
  console.log(version, mixes.length, curves.length, played.length);
})();
