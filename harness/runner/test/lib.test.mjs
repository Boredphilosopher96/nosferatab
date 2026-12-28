import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { loadCases, parseMeta } from '../lib/cases.mjs';
import { keysOf, parseSteps } from '../lib/drive.mjs';
import { quantile } from '../lib/bench.mjs';
import { browserArgv, run, splitCommand } from '../lib/exec.mjs';
import { FIXTURES } from '../lib/paths.mjs';
import { decodePng, encodePng } from '../lib/png.mjs';
import { checkExpectations, honesty } from '../lib/runner.mjs';

test('PNG survives a round trip and damaged files are rejected', () => {
  const data = Buffer.from(Array.from({ length: 5 * 3 * 4 }, (_, i) => (i * 37) % 256));
  const png = encodePng({ width: 5, height: 3, data });
  assert.deepEqual(decodePng(png), { width: 5, height: 3, data });
  assert.throws(() => decodePng(png.subarray(0, png.length - 4)), /truncated/);
  assert.throws(() => decodePng(Buffer.from('hello')), /not a PNG/);
});

test('commands split like a shell would, without running one', () => {
  assert.deepEqual(splitCommand(`a "b c" 'd "e' f\\ g ""`), ['a', 'b c', 'd "e', 'f g', '']);
  assert.throws(() => splitCommand('a "b'), /unclosed/);
});

test('a plain command gets the contract arguments and a template is filled in', () => {
  const c = { url: 'file:///x.html', width: 8, height: 6, dpr: 2 };
  assert.deepEqual(browserArgv('nosferatab', c, '/o'), ['nosferatab', 'capture', 'file:///x.html', '--viewport', '8x6', '--dpr', '2', '--wait', 'load', '--out', '/o']);
  assert.deepEqual(browserArgv('b --shot={screenshot} {width} {url}', c, '/o'), ['b', '--shot=/o/screenshot.png', '8', 'file:///x.html']);
});

test('a command that hangs is stopped, and one that does not exist is an error', async () => {
  const hung = await run(['sh', '-c', 'sleep 30 & sleep 30'], { timeout: 100 });
  assert.equal(hung.timedOut, true);
  assert.ok(hung.ms < 5000);
  const failed = await run(['sh', '-c', 'echo why >&2; exit 3'], { timeout: 5000 });
  assert.deepEqual([failed.code, failed.log], [3, 'why']);
  assert.match((await run(['/no/such/browser'], { timeout: 1000 })).error, /ENOENT/);
});

test('fixture metadata', () => {
  assert.deepEqual(parseMeta('<meta name="harness" content="viewport=10x20,30x40; dpr=1,2">'),
    { viewports: ['10x20', '30x40'], dprs: [1, 2], schemes: ['light'], media: ['screen'], benchOnly: false });
  assert.deepEqual(parseMeta('<meta name="harness" content="scheme=light,dark; media=print">').schemes, ['light', 'dark']);
  assert.throws(() => parseMeta('<meta name="harness" content="dpi=2">'), /bad harness meta/);
});

test('the input that a fixture asks for', () => {
  const steps = (json) => parseSteps(`<script type="application/json" id="harness-steps">${json}</script>`);
  assert.deepEqual(parseSteps('<p>'), []);
  assert.deepEqual(steps('[{"click": "#a", "count": 2}]'), [{ click: '#a', count: 2 }]);
  assert.throws(() => steps('[{"tap": "#a"}]'), /exactly one of/);
  assert.throws(() => steps('[{"press": "Hyper+x"}]'), /unknown key "Hyper"/);
  assert.equal(keysOf('Shift+a'), '\uE008a');
});

test('fixtures have unique ids, no network access and no time or random input', () => {
  const ids = loadCases({ bench: true }).map((c) => c.id);
  assert.equal(new Set(ids).size, ids.length);
  for (const c of loadCases({ bench: true })) {
    const html = fs.readFileSync(c.file, 'utf8').replaceAll('http://www.w3.org/', '');
    assert.doesNotMatch(html, /https?:(?!\/\/example\.test\b)|Math\.random|Date\.now|new Date(?!\([^)])/, c.id);
    for (const [, ref] of html.matchAll(/\.\.\/(assets\/[\w./-]+)/g)) assert.ok(fs.existsSync(path.join(FIXTURES, ref)), `${c.id}: ${ref}`);
  }
});

test('expectations hold each check on its own', () => {
  const report = { cases: [
    { id: 'a', geometry: { status: 'pass' }, pixels: { status: 'fail' }, styles: { status: 'missing' } },
    { id: 'b', status: 'error' },
  ] };
  const expected = { geometry: ['b', 'not-run'], pixels: ['a'], styles: [] };
  assert.deepEqual(checkExpectations(report, expected), {
    regressions: ['b (geometry)', 'a (pixels)'], improvements: ['a (geometry)'],
  });
});

test('quantiles interpolate', () => {
  assert.equal(quantile([1, 2, 3, 4], 0.5), 2.5);
  assert.equal(quantile([7], 0.9), 7);
});

test('a wrong case is unreported unless a gap that is no false alarm explains it', () => {
  const r = (id, ok, exact, ...gaps) => ({ id, own: { exact, gaps },
    ...Object.fromEntries(['geometry', 'pixels', 'styles'].map((a) => [a, { status: ok ? 'pass' : 'fail' }])) });
  const matching = ['a', 'b', 'c'].map((id) => r(id, true, false, 'noise'));
  assert.deepEqual(honesty([...matching, r('exact', false, true, 'scroll'), r('noisy', false, false, 'noise'),
    r('known', false, false, 'noise', 'grid')]), { unreported: ['exact', 'noisy'], falseAlarms: ['noise'] });
  assert.equal(honesty([{ id: 'other browser' }]), null);
});
