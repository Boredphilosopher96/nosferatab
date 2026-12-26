// Compares Nosferatab's results with Chromium's. Only what Chromium passes counts.
export const FIRST = ['dom', 'html/dom', 'html/semantics', 'html/canvas', 'css/css-flexbox', 'css/css-grid', 'css/css-position',
  'css/css-tables', 'css/css-overflow', 'css/cssom', 'css/cssom-view', 'css/selectors', 'css/css-cascade', 'uievents',
  'pointerevents', 'resize-observer', 'intersection-observer', 'fetch', 'xhr'];

export const areaOf = (url, areas) => areas.filter((a) => url.startsWith(`/${a}/`)).sort((a, b) => b.length - a.length)[0] ?? url.split('/')[1];

// Some checks have the test server's ports in their names, and those differ from run to run.
const portless = (name) => name.replace(/(\.test|localhost|127\.0\.0\.1):\d+/g, '$1');

// The checks of one result that pass: its subtests, or the picture or survival as a whole.
export function passes(result) {
  if (!result) return [];
  if (result.tests) return Object.keys(result.tests).filter((k) => result.tests[k] === 'PASS').map(portless);
  return result.status === 'PASS' ? [''] : [];
}

const state = (all, name) => Object.entries(all ?? {}).find(([k]) => portless(k) === name)?.[1];

export function compareRuns(theirs, ours, areas) {
  const rows = new Map(), missing = [];
  for (const [url, reference] of Object.entries(theirs)) {
    const mine = ours[url];
    if (!mine) continue;
    const area = areaOf(url, areas);
    if (!rows.has(area)) rows.set(area, { area, files: 0, filesOk: 0, checks: 0, checksOk: 0, pictures: 0, picturesOk: 0, crash: 0, timeout: 0 });
    const row = rows.get(area), want = passes(reference), have = new Set(passes(mine));
    if (mine.status === 'CRASH') row.crash++;
    if (mine.status === 'TIMEOUT' && reference.status !== 'TIMEOUT') row.timeout++;
    if (!want.length) continue;
    const lost = want.filter((k) => !have.has(k));
    row.files++;
    if (!lost.length) row.filesOk++;
    if (reference.tests) { row.checks += want.length; row.checksOk += want.length - lost.length; }
    else { row.pictures++; if (!lost.length) row.picturesOk++; }
    if (lost.length) missing.push({ url, area, status: mine.status, message: mine.message, of: want.length, lost: lost.map((k) => [k, state(mine.tests, k) ?? 'MISSING', state(mine.why, k) ?? '']) });
  }
  return { rows: [...rows.values()], missing };
}

const share = (ok, all) => (all ? `${ok} / ${all} (${Math.floor((100 * ok) / all)}%)` : '');

export function markdown(rows) {
  const total = { area: '**All**', crash: 0, timeout: 0 };
  for (const r of rows) for (const [k, v] of Object.entries(r)) if (k !== 'area') total[k] = (total[k] ?? 0) + v;
  return ['| Area | Script checks | Pictures and crash tests | Test files | Crashes | Time-outs |', '|---|---|---|---|---|---|',
    ...[...rows, total].map((r) => `| ${r.area} | ${share(r.checksOk, r.checks)} | ${share(r.picturesOk, r.pictures)} | ${share(r.filesOk, r.files)} | ${r.crash} | ${r.timeout} |`)].join('\n');
}
