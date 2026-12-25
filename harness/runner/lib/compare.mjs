// Compares one capture with its reference. Pure functions: no I/O, no process state.

// Values that depend on layout. When an element's geometry is already wrong these differ as a
// consequence, so they are only reported as style differences on elements whose geometry matches.
const LAYOUT_DEPENDENT = new RegExp('^(' + [
  'width', 'height', 'inline-size', 'block-size', 'top', 'right', 'bottom', 'left', 'inset-.*', 'margin-.*',
  'padding-.*', 'perspective-origin', 'transform-origin', 'transform', 'translate', 'grid-template-(rows|columns)',
].join('|') + ')$');

// Longhands an engine must report for every element. Anything else it reports is compared as well.
export const REQUIRED_STYLES = `
align-content align-items align-self animation-delay animation-direction animation-duration animation-fill-mode
animation-iteration-count animation-name animation-play-state animation-timing-function aspect-ratio
backdrop-filter background-attachment background-blend-mode background-clip background-color background-image
background-origin background-position-x background-position-y background-repeat background-size
border-bottom-color border-bottom-left-radius border-bottom-right-radius border-bottom-style border-bottom-width
border-collapse border-image-outset border-image-repeat border-image-slice border-image-source border-image-width
border-left-color border-left-style border-left-width border-right-color border-right-style border-right-width
border-spacing border-top-color border-top-left-radius border-top-right-radius border-top-style border-top-width
bottom box-shadow box-sizing clear clip-path color column-count column-gap column-width content cursor direction
display filter flex-basis flex-direction flex-grow flex-shrink flex-wrap float font-family font-size font-style
font-variant-caps font-variant-numeric font-weight grid-auto-columns grid-auto-flow grid-auto-rows
grid-column-end grid-column-start grid-row-end grid-row-start grid-template-areas grid-template-columns
grid-template-rows height isolation justify-content justify-items justify-self left letter-spacing line-height
list-style-image list-style-position list-style-type margin-bottom margin-left margin-right margin-top mask-image
max-height max-width min-height min-width mix-blend-mode object-fit object-position opacity order outline-color
outline-offset outline-style outline-width overflow-wrap overflow-x overflow-y padding-bottom padding-left
padding-right padding-top perspective perspective-origin pointer-events position right rotate row-gap scale
table-layout text-align text-decoration-color text-decoration-line text-decoration-style
text-decoration-thickness text-indent text-overflow text-shadow text-transform top transform transform-origin
transform-style transition-delay transition-duration transition-property transition-timing-function translate
unicode-bidi user-select vertical-align visibility white-space-collapse text-wrap-mode width word-break
word-spacing writing-mode z-index`.trim().split(/\s+/);

export const DEFAULT_TOLERANCE = {
  channel: 0, // largest per-channel difference (0-255) that does not count as a differing pixel
  pixels: 0, // differing pixels allowed per case
  geometry: 1 / 64, // CSS px: one unit of Chromium's layout precision
};

export function comparePixels(ref, act, geometry, tolerance = DEFAULT_TOLERANCE) {
  const { width, height } = ref;
  if (act.width !== width || act.height !== height) {
    return {
      status: 'fail', reason: 'size', expected: [width, height], actual: [act.width, act.height],
      differing: width * height, ratio: 1, similarity: 0,
    };
  }
  const mask = new Uint8Array(width * height);
  const samples = []; // the first few differing pixels, as [x, y, expected, actual]
  let differing = 0, maxDelta = 0, total = 0;
  let x0 = width, y0 = height, x1 = -1, y1 = -1;
  for (let i = 0, p = 0; i < mask.length; i++, p += 4) {
    let d = 0;
    for (let k = 0; k < 4; k++) d = Math.max(d, Math.abs(ref.data[p + k] - act.data[p + k]));
    if (!d) continue;
    total += d;
    if (d > maxDelta) maxDelta = d;
    if (d <= tolerance.channel) continue;
    mask[i] = 1;
    differing++;
    const x = i % width, y = (i / width) | 0;
    if (x < x0) x0 = x;
    if (x > x1) x1 = x;
    if (y < y0) y0 = y;
    if (y > y1) y1 = y;
    if (samples.length < 40) samples.push([x, y, [...ref.data.subarray(p, p + 4)], [...act.data.subarray(p, p + 4)]]);
  }
  const result = {
    status: differing > tolerance.pixels ? 'fail' : 'pass',
    differing, ratio: differing / mask.length, maxDelta, similarity: 1 - total / (255 * mask.length),
  };
  if (differing) {
    result.bounds = [x0, y0, x1 - x0 + 1, y1 - y0 + 1];
    result.elements = geometry ? blame(mask, width, height, geometry) : [];
    result.samples = samples;
    result.mask = mask; // for the diff image; dropped from the JSON report
  }
  return result;
}

// Charges each differing pixel to the last element in document order whose reference box covers it.
// This ignores z-index, so it is a pointer to where to look and not a verdict.
function blame(mask, width, height, geometry) {
  const { elements, viewport: { dpr } } = geometry;
  const owner = new Uint32Array(mask.length);
  elements.forEach((e, n) => {
    for (const [bx, by, bw, bh] of e.rects?.length ? e.rects : [e.box]) {
      const left = Math.max(0, Math.floor(bx * dpr)), right = Math.min(width, Math.ceil((bx + bw) * dpr));
      const top = Math.max(0, Math.floor(by * dpr)), bottom = Math.min(height, Math.ceil((by + bh) * dpr));
      if (left < right) for (let y = top; y < bottom; y++) owner.fill(n + 1, y * width + left, y * width + right);
    }
  });
  const counts = new Map();
  for (let i = 0; i < mask.length; i++) if (mask[i]) counts.set(owner[i], (counts.get(owner[i]) ?? 0) + 1);
  return [...counts].sort((a, b) => b[1] - a[1]).slice(0, 10)
    .map(([n, pixels]) => ({ path: n ? elements[n - 1].path : '(outside every element)', id: elements[n - 1]?.id, pixels }));
}

const close = (a, b, eps) => a === b || (typeof a === 'number' && typeof b === 'number' && Math.abs(a - b) <= eps);
const same = (a, b, eps) => (Array.isArray(a) && Array.isArray(b)
  ? a.length === b.length && a.every((v, i) => same(v, b[i], eps)) : close(a, b, eps));

const byPath = (doc) => new Map((doc?.elements ?? []).map((e) => [e.path, e]));
const parentOf = (path) => path.slice(0, Math.max(0, path.lastIndexOf('>'))).replace(/>#shadow$/, '');

export function compareGeometry(ref, act, tolerance = DEFAULT_TOLERANCE) {
  const eps = tolerance.geometry + 1e-4; // captures round to 4 decimals
  const actual = byPath(act);
  const expected = byPath(ref);
  const diffs = [];
  for (const [path, e] of expected) {
    const a = actual.get(path);
    if (!a) { diffs.push({ path, id: e.id, kind: 'missing', own: !diffs.some((d) => d.path === parentOf(path)) }); continue; }
    const fields = {};
    for (const key of ['box', 'client', 'scroll']) if (!same(e[key], a[key], eps)) fields[key] = { expected: e[key], actual: a[key] };
    if (!same(e.rects ?? [e.box], a.rects ?? [a.box], eps) && (e.rects || a.rects)) {
      fields.rects = { expected: e.rects ?? [e.box], actual: a.rects ?? [a.box] };
    }
    const lines = (t) => (t ?? []).map((x) => x.rects);
    if (!same(lines(e.text), lines(a.text), eps)) fields.text = { expected: e.text ?? [], actual: a.text ?? [] };
    if (!Object.keys(fields).length) continue;

    // "own" separates an element that is wrong itself from one that only moved along with its parent.
    const pe = expected.get(parentOf(path)), pa = actual.get(parentOf(path));
    const shift = pe && pa ? [pa.box[0] - pe.box[0], pa.box[1] - pe.box[1]] : [0, 0];
    const move = (r) => [r[0] + shift[0], r[1] + shift[1], r[2], r[3]];
    const moved = (key, was, now) => !fields[key] || same(was.map((g) => g.map(move)), now, eps);
    const own = !!(fields.client || fields.scroll)
      || !moved('box', [[e.box]], [[a.box]])
      || !moved('rects', [e.rects ?? [e.box]], [a.rects ?? [a.box]])
      || !moved('text', lines(e.text), lines(a.text));
    diffs.push({ path, id: e.id, kind: 'changed', own, fields });
  }
  for (const [path, a] of actual) if (!expected.has(path)) diffs.push({ path, id: a.id, kind: 'extra', own: true });
  return {
    status: diffs.length ? 'fail' : 'pass',
    elements: expected.size, differing: diffs.length, own: diffs.filter((d) => d.own).length, diffs,
  };
}

const NUMBER = /-?\d*\.?\d+(?:e[-+]?\d+)?/gi;
const within = (a, b, eps) => {
  if (a.replace(NUMBER, '#') !== b.replace(NUMBER, '#')) return false;
  const x = a.match(NUMBER) ?? [], y = b.match(NUMBER) ?? [];
  return x.every((v, i) => Math.abs(v - y[i]) <= eps);
};

// Chromium computes these colors in 32-bit floats, so their last digits depend on the processor.
const FLOAT_COLOR = /\b(?:ok)?(?:lab|lch)\([^()]*\)|\bcolor\([^()]*\)/g;
const FLOAT_EPS = 2e-6;

function sameValue(a, b, eps) {
  if (a === b) return true;
  const colors = [a, b].map((v) => (v.match(FLOAT_COLOR) ?? []).join());
  if (!within(...colors, FLOAT_EPS)) return false;
  const [x, y] = [a, b].map((v) => v.replace(FLOAT_COLOR, '<color>'));
  return x === y || (/px|matrix/.test(x) && within(x, y, eps));
}

export function compareStyles(ref, act, geometry, tolerance = DEFAULT_TOLERANCE) {
  const eps = tolerance.geometry + 1e-4;
  const actual = byPath(act);
  const wrongGeometry = new Set((geometry?.diffs ?? []).map((d) => d.path));
  const known = Object.keys(ref.defaults);
  const diffs = [];
  const properties = {};
  let compared = 0, expectedValues = 0, elements = 0, excused = 0;

  const check = (path, refStyle, actStyle) => {
    const props = {};
    for (const name of known) {
      const want = refStyle[name] ?? ref.defaults[name];
      const got = actStyle[name] ?? act.defaults?.[name];
      expectedValues++;
      if (got === undefined) {
        if (REQUIRED.has(name)) props[name] = { expected: want, actual: null };
        continue;
      }
      compared++;
      if (sameValue(want, String(got), eps)) continue;
      if (wrongGeometry.has(path.split('::')[0]) && LAYOUT_DEPENDENT.test(name)) { excused++; continue; }
      props[name] = { expected: want, actual: got };
    }
    if (!Object.keys(props).length) return;
    for (const name in props) properties[name] = (properties[name] ?? 0) + 1;
    diffs.push({ path, props });
  };

  for (const e of ref.elements) {
    elements++;
    const a = actual.get(e.path);
    if (!a) { diffs.push({ path: e.path, kind: 'missing' }); continue; }
    check(e.path, e.style, a.style ?? {});
    for (const [pseudo, style] of Object.entries(e.pseudo ?? {})) {
      if (a.pseudo?.[pseudo]) check(e.path + pseudo, style, a.pseudo[pseudo]);
      else diffs.push({ path: e.path + pseudo, kind: 'missing' });
    }
    for (const pseudo in a.pseudo ?? {}) if (!e.pseudo?.[pseudo]) diffs.push({ path: e.path + pseudo, kind: 'extra' });
    actual.delete(e.path);
  }
  for (const path of actual.keys()) diffs.push({ path, kind: 'extra' });
  // With only excused values wrong, nothing blames the styles, but they don't match either.
  return {
    status: diffs.length ? 'fail' : excused ? 'unknown' : 'pass',
    elements, differing: diffs.length, excused, coverage: expectedValues ? compared / expectedValues : 1,
    properties: Object.fromEntries(Object.entries(properties).sort((x, y) => y[1] - x[1])), diffs,
  };
}
const REQUIRED = new Set(REQUIRED_STYLES);

// Reference faded to gray with differing pixels in red.
export function diffImage(ref, mask) {
  const data = Buffer.alloc(ref.data.length, 255);
  for (let i = 0, p = 0; i < mask.length; i++, p += 4) {
    if (mask[i]) { data[p] = 230; data[p + 1] = 0; data[p + 2] = 40; continue; }
    const g = (ref.data[p] * 3 + ref.data[p + 1] * 6 + ref.data[p + 2]) / 10;
    data[p] = data[p + 1] = data[p + 2] = 200 + g * 0.21;
  }
  return { width: ref.width, height: ref.height, data };
}
