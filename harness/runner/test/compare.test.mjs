import test from 'node:test';
import assert from 'node:assert/strict';
import { compareGeometry, comparePixels, compareStyles, REQUIRED_STYLES } from '../lib/compare.mjs';

const geometry = (elements, dpr = 1) => ({ format: 1, viewport: { width: 10, height: 10, dpr }, elements });
const el = (path, box, more = {}) => ({ path, box, client: [0, 0, box[2], box[3]], scroll: [0, 0, box[2], box[3]], ...more });
const image = (width, height, paint = () => [255, 255, 255, 255]) => {
  const data = Buffer.alloc(width * height * 4);
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) data.set(paint(x, y), (y * width + x) * 4);
  return { width, height, data };
};

test('identical pixels pass', () => {
  const r = comparePixels(image(4, 4), image(4, 4), null);
  assert.equal(r.status, 'pass');
  assert.equal(r.similarity, 1);
});

test('one channel level on one pixel fails by default and names the element', () => {
  const tree = geometry([el('html', [0, 0, 10, 10]), el('html>body[1]', [2, 2, 4, 4])]);
  const r = comparePixels(image(10, 10), image(10, 10, (x, y) => [x === 3 && y === 4 ? 254 : 255, 255, 255, 255]), tree);
  assert.equal(r.status, 'fail');
  assert.equal(r.differing, 1);
  assert.deepEqual(r.bounds, [3, 4, 1, 1]);
  assert.equal(r.elements[0].path, 'html>body[1]');
  const loose = { channel: 1, pixels: 0, geometry: 0 };
  assert.equal(comparePixels(image(10, 10), image(10, 10, () => [254, 255, 255, 255]), tree, loose).status, 'pass');
});

test('blame scales element boxes by device pixel ratio', () => {
  const tree = geometry([el('html', [0, 0, 10, 10]), el('html>body[1]', [5, 5, 5, 5])], 2);
  const r = comparePixels(image(20, 20), image(20, 20, (x, y) => (x === 15 && y === 15 ? [0, 0, 0, 255] : [255, 255, 255, 255])), tree);
  assert.equal(r.elements[0].path, 'html>body[1]');
});

test('a screenshot of the wrong size fails', () => {
  assert.equal(comparePixels(image(4, 4), image(5, 4), null).reason, 'size');
});

test('geometry separates the wrong element from children that moved with it', () => {
  const ref = geometry([el('html', [0, 0, 10, 10]), el('html>div[1]', [0, 0, 5, 5]), el('html>div[1]>p[1]', [1, 1, 2, 2])]);
  const act = geometry([el('html', [0, 0, 10, 10]), el('html>div[1]', [3, 0, 5, 5]), el('html>div[1]>p[1]', [4, 1, 2, 2])]);
  const r = compareGeometry(ref, act);
  assert.equal(r.differing, 2);
  assert.deepEqual(r.diffs.filter((d) => d.own).map((d) => d.path), ['html>div[1]']);
});

test('geometry accepts one layout unit and reports missing, extra and text differences', () => {
  const ref = geometry([el('html', [0, 0, 10, 10]), el('html>a[1]', [0, 0, 1, 1])]);
  assert.equal(compareGeometry(ref, geometry([el('html', [0.0156, 0, 10, 10]), el('html>a[1]', [0, 0, 1, 1])])).status, 'pass');
  const r = compareGeometry(ref, geometry([el('html', [0, 0, 10, 10]), el('html>b[1]', [0, 0, 1, 1])]));
  assert.deepEqual(r.diffs.map((d) => d.kind), ['missing', 'extra']);
  const text = (x) => geometry([el('html', [0, 0, 10, 10], { text: [{ text: 'a', rects: [[x, 0, 1, 1]] }] })]);
  assert.ok(compareGeometry(text(0), text(2)).diffs[0].fields.text);
});

const full = Object.fromEntries(REQUIRED_STYLES.map((n) => [n, 'x']));
const styles = (defaults, style = {}) => ({ format: 1, defaults, elements: [{ path: 'html', style }] });

test('styles compare through defaults, whichever way they are split', () => {
  const ref = styles({ ...full, color: 'red' });
  assert.equal(compareStyles(ref, styles({ ...full, color: 'blue' }, { color: 'red' })).status, 'pass');
  const r = compareStyles(ref, styles({ ...full, color: 'blue' }));
  assert.deepEqual(r.properties, { color: 1 });
});

test('a required property that is not reported fails, an optional one only lowers coverage', () => {
  const ref = styles({ ...full, 'corner-shape': 'round' });
  const optional = compareStyles(ref, styles(full));
  assert.equal(optional.status, 'pass');
  assert.ok(optional.coverage < 1);
  const { color, ...rest } = full;
  assert.equal(compareStyles(ref, styles(rest)).status, 'fail');
});

test('layout-dependent values are ignored only on elements with wrong geometry', () => {
  const ref = styles({ ...full, width: '10px' }), act = styles({ ...full, width: '12px' });
  assert.equal(compareStyles(ref, act).status, 'fail');
  assert.equal(compareStyles(ref, act, { diffs: [{ path: 'html' }] }).status, 'unknown');
  assert.equal(compareStyles(ref, ref, { diffs: [{ path: 'html' }] }).status, 'pass');
  assert.equal(compareStyles(ref, styles({ ...full, width: '10.01px' })).status, 'pass');
});

test('only the last digits of a wide color may differ', () => {
  const style = Object.fromEntries(REQUIRED_STYLES.map((n) => [n, 'x']));
  const doc = (color) => ({ format: 1, defaults: { ...style, color }, elements: [{ path: 'html', style: {} }] });
  const same = (a, b) => compareStyles(doc(a), doc(b)).status;
  assert.equal(same('oklab(0.7 -0.00448011 0.1)', 'oklab(0.7 -0.00448024 0.1)'), 'pass');
  assert.equal(same('oklab(0.7 -0.00448011 0.1)', 'oklab(0.7 -0.00449 0.1)'), 'fail');
  assert.equal(same('oklab(0.7 0.01 0.1) 0px 1px', 'oklab(0.7 0.011 0.1) 0px 1px'), 'fail');
  assert.equal(same('oklab(0.7 0.01 0.1) 0px 1px', 'oklab(0.7 0.01 0.1) 0px 1.01px'), 'pass');
  assert.equal(same('rgb(1, 2, 3)', 'rgb(1, 2, 4)'), 'fail');
});
