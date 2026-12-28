// Draws benchmark-light.svg and benchmark-dark.svg, the chart in the README, from the figures below.
//   node docs/assets/make-charts.mjs
// Where the figures come from: docs/performance.md, "Figures in the README". Change both together.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));

// name, where, Chromium, Nosferatab, unit
const GROUPS = [
  ['Time', [
    ['CI suite, all tests pass', 'M1 Max', 6.37, 3.18, 's'],
    ['CI suite, two tests fail and retry', 'M1 Max', 8.12, 4.73, 's'],
    ['Export a chart as a picture', 'M1 Max', 1.27, 0.83, 's'],
    ['34 of Grafana’s own tests', 'M1 Max', 42.9, 33.8, 's'],
    ['Superset’s own 126 tests', 'Linux', 423, 379, 's'],
  ]],
  ['Peak memory', [
    ['Developing with Vite', 'M1 Max', 196, 82, 'MB'],
    ['34 of Grafana’s own tests', 'M1 Max', 2033, 906, 'MB'],
    ['Superset’s own 126 tests', 'Linux', 1411, 976, 'MB'],
  ]],
];

const THEMES = {
  light: { ink: '#1f2328', soft: '#59636e', track: '#e4e7eb', line: '#8c959f', mark: '#c8203a' },
  dark: { ink: '#f0f6fc', soft: '#9198a1', track: '#262c36', line: '#656c76', mark: '#e5484d' },
};

const W = 860;
const X = 300; // where the bars begin
const FULL = 360; // the width of Chromium's 100%
const ROW = 34;
const number = (n) => n.toLocaleString('en-US');

function draw(c) {
  const out = [];
  const text = (x, y, s, { size = 13, fill = c.ink, weight = 400, anchor = 'start' } = {}) =>
    out.push(`<text x="${x}" y="${y}" font-size="${size}" fill="${fill}" font-weight="${weight}" text-anchor="${anchor}">${s}</text>`);
  let y = 22;
  text(0, y, 'Nosferatab’s share of what Chromium takes', { size: 16, weight: 600 });
  text(X + FULL, y, 'Chromium = 100%', { size: 12, fill: c.soft, anchor: 'end' });
  const top = y + 12;
  y += 16;
  for (const [group, rows] of GROUPS) {
    y += 22;
    text(0, y, group, { size: 12, fill: c.soft, weight: 600 });
    y += 8;
    for (const [name, where, theirs, ours, unit] of rows) {
      const share = ours / theirs;
      const w = Math.round(FULL * share);
      const mid = y + ROW / 2;
      text(0, mid + 4.5, `${name} <tspan fill="${c.soft}" font-size="11">${where}</tspan>`);
      out.push(`<rect x="${X}" y="${mid - 8}" width="${FULL}" height="16" fill="${c.track}"/>`);
      out.push(`<path d="M${X} ${mid - 8}h${w - 4}a4 4 0 0 1 4 4v8a4 4 0 0 1 -4 4h-${w - 4}z" fill="${c.mark}"/>`);
      text(X + FULL + 14, mid + 4.5, `${Math.round(share * 100)}%`, { weight: 600 });
      text(W, mid + 4.5, `${number(ours)} of ${number(theirs)} ${unit}`, { size: 12, fill: c.soft, anchor: 'end' });
      y += ROW;
    }
  }
  out.push(`<path d="M${X + FULL + 0.5} ${top}V${y}" stroke="${c.line}" stroke-dasharray="3 3"/>`);
  const label = GROUPS.map(([g, rows]) => `${g}: ${rows.map(([n, , t, o, u]) => `${n}, ${o} of ${t} ${u}`).join('; ')}`).join('. ');
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${y + 8}" width="${W}" height="${y + 8}" role="img" aria-label="${label}" font-family="-apple-system, BlinkMacSystemFont, 'Segoe UI', 'Noto Sans', Helvetica, Arial, sans-serif">
${out.join('\n')}
</svg>
`;
}

for (const [name, colors] of Object.entries(THEMES)) fs.writeFileSync(path.join(HERE, `benchmark-${name}.svg`), draw(colors));
