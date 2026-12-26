// Filters the rows and adds them up.
let rows = [];
export function answer(data) {
  if (data.kind === 'rows') { rows = data.rows; return undefined; }
  const { turn, days, device, sources, text } = data;
  const wanted = new Set(sources), from = 90 - days;
  const visible = [], users = new Float64Array(days), sessions = new Float64Array(days), revenue = new Float64Array(days);
  const totals = { users: 0, sessions: 0, views: 0, conversions: 0, revenue: 0, engagement: 0 };
  const bySource = new Map(), byCountry = new Map(), heat = Array.from({ length: 7 }, () => new Array(24).fill(0));
  for (const r of rows) {
    if (r.day < from || (device !== 'all' && r.device !== device)) continue;
    if (wanted.size && !wanted.has(r.source)) continue;
    if (text && !r.path.includes(text)) continue;
    visible.push(r.id);
    const d = r.day - from;
    users[d] += r.users; sessions[d] += r.sessions; revenue[d] += r.revenue;
    totals.users += r.users; totals.sessions += r.sessions; totals.views += r.views;
    totals.conversions += r.conversions; totals.revenue += r.revenue; totals.engagement += r.engagement;
    bySource.set(r.source, (bySource.get(r.source) ?? 0) + r.sessions);
    byCountry.set(r.country, (byCountry.get(r.country) ?? 0) + r.sessions);
    heat[r.day % 7][r.seconds % 24] += r.sessions;
  }
  totals.engagement = visible.length ? totals.engagement / visible.length : 0;
  const top = (m) => [...m].sort((a, b) => b[1] - a[1] || (a[0] < b[0] ? -1 : 1));
  return { turn, visible, totals, series: { from, users, sessions, revenue }, bySource: top(bySource), byCountry: top(byCountry), heat };
}
