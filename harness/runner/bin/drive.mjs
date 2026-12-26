#!/usr/bin/env node
// Captures one driven case (lib/drive.mjs) in the browser EXE, or in the pinned Chromium with `chromium`.
import { loadCases } from '../lib/cases.mjs';
import { captureDriven } from '../lib/drive.mjs';
import { writeCapture } from '../lib/refs.mjs';
import { Browser } from '../../wpt/lib/browser.mjs';
import fs from 'node:fs';
import { parseArgs } from 'node:util';

const { values: o, positionals: [exe, id] } = parseArgs({
  allowPositionals: true, options: { out: { type: 'string' }, 'inject-css': { type: 'string' } },
});
const c = loadCases({ filter: id }).find((x) => x.id === id);
if (!exe || !c || !o.out) {
  console.error('usage: drive.mjs EXE|chromium CASE --out DIR [--inject-css FILE]');
  process.exit(2);
}
const browser = exe === 'chromium' ? await Browser.chromium() : Browser.nosferatab(exe);
try {
  const css = o['inject-css'] && fs.readFileSync(o['inject-css'], 'utf8');
  const shot = await captureDriven(browser, c, { css });
  writeCapture(o.out, shot);
  if (shot.problems.length) console.error(shot.problems.join('\n'));
} catch (e) {
  console.error(e.message, browser.log);
  process.exitCode = 1;
} finally { await browser.kill(); }
