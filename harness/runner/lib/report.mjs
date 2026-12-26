// Human-readable views of a report: a markdown summary for CI and a browsable HTML page.
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { ASPECTS } from './runner.mjs';
import { refsDir } from './paths.mjs';

const pct = (t) => `${(t.rate * 100).toFixed(1)}%`;

export function detail(r) {
  if (r.error) return r.error;
  const parts = [];
  const { geometry: g, pixels: p, styles: s } = r;
  if (g.status === 'missing') parts.push('geometry not reported');
  else if (g.status === 'fail') {
    const first = g.diffs.find((d) => d.own) ?? g.diffs[0];
    parts.push(`geometry: ${g.differing}/${g.elements} elements, first ${first.path}`);
  }
  if (p.status === 'missing') parts.push('no screenshot');
  else if (p.reason === 'size') parts.push(`screenshot is ${p.actual.join('x')}, expected ${p.expected.join('x')}`);
  else if (p.status === 'fail') parts.push(`pixels: ${p.differing} differ (${(p.ratio * 100).toFixed(2)}%)`);
  if (s.status === 'missing') parts.push('styles not reported');
  else if (s.status === 'unknown') parts.push(`styles: ${s.excused} values wait for the right layout`);
  else if (s.status === 'fail') {
    const top = Object.entries(s.properties).slice(0, 3).map(([k, n]) => `${k} x${n}`).join(', ');
    parts.push(`styles: ${s.differing}/${s.elements} elements${top ? ` (${top})` : ''}`);
  }
  return parts.join('; ');
}

// One row of the results table that shows progress over time.
export function resultRow(report, commit, date) {
  const s = report.summary;
  const cell = (t) => `${t.passed} (${Math.round(t.rate * 100)}%)`;
  return `| ${date} | ${commit} | ${report.platform} | ${s.total} | ${ASPECTS.map((a) => cell(s[a])).join(' | ')} | ${cell(s)} | ${report.honesty?.unreported.length ?? ''} |\n`;
}

export function markdown(report, expectations) {
  const s = report.summary;
  const out = [`### Rendering match: ${s.passed}/${s.total} cases (${pct(s)})`, '',
    `Reference: Chromium ${report.chromium} on ${report.platform}.`, '',
    '| Check | Passed | Rate |', '| --- | ---: | ---: |'];
  for (const a of ASPECTS) out.push(`| ${a} | ${s[a].passed}/${s[a].total} | ${pct(s[a])} |`);
  out.push('', `The browser reports ${Math.round(s.coverage * 100)}% of the computed properties that Chromium has, and only those count for styles.`);
  out.push('', '| Group | Passed | Rate |', '| --- | ---: | ---: |');
  for (const [g, t] of Object.entries(s.groups)) out.push(`| ${g} | ${t.passed}/${t.total} | ${pct(t)} |`);
  if (expectations?.regressions.length) out.push('', '**Regressions**', '', ...expectations.regressions.map((id) => `- ${id}`));
  if (expectations?.improvements.length) out.push('', '**Newly passing**', '', ...expectations.improvements.map((id) => `- ${id}`));
  const { unreported = [], falseAlarms = [] } = report.honesty ?? {};
  if (unreported.length) out.push('', '**Wrong, but the browser reported no gap that explains it**', '', ...unreported.map((id) => `- ${id}`));
  if (falseAlarms.length) out.push('', '**Gaps reported in cases that match**', '', ...falseAlarms.map((g) => `- ${g}`));
  const failing = report.cases.filter((r) => r.status !== 'pass');
  if (failing.length) {
    out.push('', '<details><summary>Failing cases</summary>', '');
    for (const r of failing.slice(0, 200)) out.push(`- \`${r.id}\`: ${detail(r).replace(/\s+/g, ' ').slice(0, 300)}`);
    out.push('', '</details>');
  }
  return `${out.join('\n')}\n`;
}

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
const json = (v) => esc(JSON.stringify(v));

function caseHtml(r, out) {
  const file = (dir, name) => {
    const p = path.join(dir, name);
    return fs.existsSync(p) ? esc(pathToFileURL(p).href.replace(pathToFileURL(out).href, '.')) : null;
  };
  const dir = path.join(out, 'cases', r.id);
  const images = [['Chromium', file(dir, 'reference.png')],
    ['Actual', file(dir, 'screenshot.png')], ['Difference', file(dir, 'diff.png')]]
    .filter(([, src]) => src).map(([label, src]) => `<figure><figcaption>${label}</figcaption><img loading="lazy" src="${src}" alt=""></figure>`);
  const geometry = (r.geometry?.diffs ?? []).filter((d) => d.own).slice(0, 30).map((d) => `<tr><td>${esc(d.path)}${d.id ? ` #${esc(d.id)}` : ''}</td><td>${d.kind === 'changed'
    ? Object.entries(d.fields).map(([k, v]) => `${k}: ${json(v.expected)} &rarr; ${json(v.actual)}`).join('<br>') : d.kind}</td></tr>`);
  const styles = (r.styles?.diffs ?? []).slice(0, 30).map((d) => `<tr><td>${esc(d.path)}</td><td>${d.props
    ? Object.entries(d.props).slice(0, 20).map(([k, v]) => `${esc(k)}: ${esc(v.expected)} &rarr; ${v.actual === null ? '<i>not reported</i>' : esc(v.actual)}`).join('<br>') : d.kind}</td></tr>`);
  const pixels = (r.pixels?.elements ?? []).map((e) => `<tr><td>${esc(e.path)}</td><td>${e.pixels} px</td></tr>`);
  const table = (title, rows) => (rows.length ? `<h3>${title}</h3><table>${rows.join('')}</table>` : '');
  return `<details${r.status === 'pass' ? '' : ' open'} class="${r.status}"><summary><b>${r.status}</b> ${esc(r.id)} <span>${esc(detail(r))}</span></summary>
<div class="images">${images.join('')}</div>${table('Geometry: elements wrong themselves', geometry)}${table('Pixels: where they differ', pixels)}${table('Styles', styles)}${r.log ? `<pre>${esc(r.log)}</pre>` : ''}</details>`;
}

export function writeReport(report, out, expectations) {
  for (const r of report.cases) { // keep the page self-contained, so that CI can upload the folder as is
    const ref = path.join(refsDir(report.platform), r.id, 'screenshot.png');
    if (r.status !== 'pass') fs.copyFileSync(ref, path.join(out, 'cases', r.id, 'reference.png'));
  }
  fs.writeFileSync(path.join(out, 'report.json'), `${JSON.stringify({ ...report, expectations }, null, 1)}\n`);
  fs.writeFileSync(path.join(out, 'summary.md'), markdown(report, expectations));
  const s = report.summary;
  fs.writeFileSync(path.join(out, 'index.html'), `<!doctype html><meta charset="utf-8"><title>Rendering match ${pct(s)}</title>
<style>body{font:14px/1.5 system-ui,sans-serif;margin:24px;color:#1a1a1a;background:#fff}details{border:1px solid #d8d8d8;border-radius:6px;margin:8px 0;padding:8px 12px}
summary{cursor:pointer}summary span{color:#666}.pass b{color:#137333}.fail b,.error b,.timeout b{color:#b3261e}.images{display:flex;gap:12px;overflow:auto}
figure{margin:12px 0}img{max-width:420px;border:1px solid #d8d8d8}table{border-collapse:collapse;font:12px/1.5 ui-monospace,monospace}
td{border-top:1px solid #eee;padding:4px 12px 4px 0;vertical-align:top;word-break:break-word}pre{background:#f5f5f5;padding:8px;overflow:auto}</style>
<h1>${s.passed}/${s.total} cases match (${pct(s)})</h1>
<p>Chromium ${esc(report.chromium)} on ${esc(report.platform)}. ${ASPECTS.map((a) => `${a} ${pct(s[a])}`).join(', ')}.</p>
${[...report.cases].sort((a, b) => (a.status === 'pass') - (b.status === 'pass')).map((r) => caseHtml(r, out)).join('\n')}\n`);
}
