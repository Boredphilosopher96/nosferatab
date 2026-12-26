// Playwright brings a Chromium of its own, which is older than the pinned one and differs from it. So
// every script that starts one has to say which.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { HARNESS } from '../lib/paths.mjs';

test('no script starts the Chromium that Playwright brings', () => {
  const root = path.dirname(HARNESS);
  const files = execFileSync('git', ['ls-files', '*.js', '*.mjs', '*.cjs', '*.ts'], { cwd: root, encoding: 'utf8' }).split('\n').filter(Boolean);
  const wrong = [];
  for (const file of files) {
    const text = fs.readFileSync(path.join(root, file), 'utf8');
    for (const { index } of text.matchAll(/\bchromium\s*\.\s*(launch|launchServer|launchPersistentContext)\s*\(/g)) {
      // The call up to the end of its line, or of its options when they take several.
      const call = text.slice(index, index + 400);
      const end = call.search(/\)\s*[;,\n]/);
      if (!/executablePath/.test(end < 0 ? call : call.slice(0, end + 1))) wrong.push(`${file}:${text.slice(0, index).split('\n').length}`);
    }
  }
  assert.deepEqual(wrong, [], 'use launch() of tools/pinned.js, or give executablePath');
});
