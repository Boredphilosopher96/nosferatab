// Made-up traffic, the same on every run.
const next = (seed) => () => { seed = Math.imul(seed ^ (seed >>> 15), 0x2c1b3c6d) + 0x9e3779b9 | 0; return ((seed ^ (seed >>> 13)) >>> 0) / 4294967296; };
export const NAMES = ['Direct', 'Search', 'Social', 'Mail'];
export const COLORS = ['#2563eb', '#f97316', '#16a34a', '#a855f7'];
const START = Date.UTC(2026, 0, 1);

// One row a minute with a value for each name. `from` moves the window, as live data does.
export function series(count, from = 0) {
  const rows = new Array(count);
  for (let i = 0; i < count; i++) {
    const t = from + i, r = next(t * 7919 + 13), row = { t: START + t * 60000 };
    NAMES.forEach((n, k) => { row[n] = Math.round(400 + 260 * Math.sin(t / (90 + 40 * k) + k) + 120 * Math.sin(t / 17 + k) + 90 * r()); });
    rows[i] = row;
  }
  return rows;
}
export function dots(count, from = 0) {
  const out = new Array(count);
  for (let i = 0; i < count; i++) {
    const r = next(i * 104729 + 7), a = r(), b = r(), c = r(), g = Math.floor(r() * 4), w = from * 0.02 + i;
    out[i] = { id: i, x: a * 100 + Math.sin(w), y: (a * 0.6 + b * 0.4) * 1000 + 20 * Math.cos(w), r: 1.5 + c * 4, group: g };
  }
  return out;
}
