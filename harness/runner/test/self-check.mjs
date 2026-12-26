#!/usr/bin/env node
// Proves that the harness can tell right from wrong on this platform: Chromium must match its own
// references everywhere, and Chromium with an altered stylesheet must match nowhere.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { HARNESS, OUT } from '../lib/paths.mjs';
import { detail } from '../lib/report.mjs';

const adapter = path.join(HARNESS, 'runner', 'bin', 'chromium-capture.mjs');
const driver = path.join(HARNESS, 'runner', 'bin', 'drive.mjs');
const suite = (name, options = '') => {
  const command = `"${process.execPath}" "${adapter}"${options}`;
  const out = path.join(OUT, name);
  const { status } = spawnSync(process.execPath, [path.join(HARNESS, 'runner', 'bin', 'harness.mjs'), 'run', '--browser', command,
    '--driver', `"${process.execPath}" "${driver}" chromium${options}`, '--out', out],
    { stdio: ['ignore', 'ignore', 'inherit'] });
  const report = JSON.parse(fs.readFileSync(path.join(out, 'report.json'), 'utf8'));
  console.log(`${name}: ${report.summary.passed}/${report.summary.total} match, exit code ${status}`);
  return { status, report };
};
const failed = (report) => report.cases.filter((r) => r.status !== 'pass').map((r) => `${r.id}: ${detail(r)}`).join('\n');

const same = suite('self');
assert.equal(failed(same.report), '', 'Chromium does not match its own references');
assert.equal(same.status, 0);

const altered = suite('altered', ` --inject-css "${path.join(HARNESS, 'runner', 'test', 'altered.css')}"`);
assert.equal(altered.status, 1);
assert.equal(altered.report.summary.errors, 0);
assert.equal(altered.report.summary.passed, 0, 'an altered page passed');

const paragraph = altered.report.cases.find((r) => r.id === '02-text/paragraph');
assert.ok(paragraph.geometry.diffs.some((d) => d.own && d.path === 'html>body[2]'), 'the altered body is reported as wrong itself');
assert.equal(paragraph.styles.properties.color, 2, 'both recolored paragraphs are reported');
assert.ok(paragraph.pixels.elements.some((e) => e.path.endsWith('p[1]')));
console.log('self-check passed');
