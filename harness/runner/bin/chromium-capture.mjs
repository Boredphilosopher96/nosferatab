#!/usr/bin/env node
// Chromium behind the command that CONTRACT.md defines, so the runner can check itself against it.
// --inject-css FILE alters the page before capture, which stands in for a browser that renders wrongly.
import fs from 'node:fs';
import { pathToFileURL } from 'node:url';
import path from 'node:path';
import { parseArgs } from 'node:util';
import { Chromium } from '../lib/chromium.mjs';
import { pinFontRendering } from '../lib/fonts.mjs';
import { writeCapture } from '../lib/refs.mjs';

let options, url;
try {
  const { values, positionals } = parseArgs({
    allowPositionals: true,
    options: {
      viewport: { type: 'string', default: '800x600' }, dpr: { type: 'string', default: '1' },
      out: { type: 'string' }, 'inject-css': { type: 'string' }, wait: { type: 'string', default: 'load' },
    },
  });
  const size = values.viewport.match(/^(\d+)x(\d+)$/);
  if (positionals[0] !== 'capture' || positionals.length !== 2 || !size || !(Number(values.dpr) > 0) || !values.out || values.wait !== 'load') {
    throw new Error('usage: chromium-capture capture URL --viewport WxH --dpr N --out DIR [--wait load] [--inject-css FILE]');
  }
  url = positionals[1];
  if (!/^[a-z]+:/.test(url)) url = pathToFileURL(path.resolve(url)).href;
  options = { ...values, width: Number(size[1]), height: Number(size[2]), dpr: Number(values.dpr) };
} catch (e) { console.error(e.message); process.exit(2); }

const css = options['inject-css'] && fs.readFileSync(options['inject-css'], 'utf8');
pinFontRendering();
const browser = await Chromium.launch();
try {
  const { png, snapshot, problems } = await browser.capture({ url, ...options }, { css });
  for (const p of problems) console.error(p);
  writeCapture(options.out, { png, snapshot });
} catch (e) {
  console.error(e.message);
  process.exitCode = /timed out/.test(e.message) ? 4 : 3;
} finally { await browser.close(); }
