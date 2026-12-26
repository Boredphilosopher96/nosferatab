// Made-up analytics data. The same arguments always give the same data.
const mulberry = (a) => () => {
  a = (a + 0x6d2b79f5) | 0;
  let t = Math.imul(a ^ (a >>> 15), 1 | a);
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
};

export const SOURCES = ['google', '(direct)', 'newsletter', 'bing', 'partner.example', 'social.example', 'docs', 'ads'];
const MEDIUMS = ['organic', '(none)', 'email', 'organic', 'referral', 'social', 'referral', 'cpc'];
export const COUNTRIES = ['United States', 'India', 'Germany', 'Brazil', 'Japan', 'Norway', 'France', 'Kenya', 'Canada', 'Türkiye'];
export const DEVICES = ['desktop', 'mobile', 'tablet'];
const SECTIONS = ['shop', 'blog', 'docs', 'account', 'pricing', 'campaigns', 'support'];
const WORDS = ['summer', 'running', 'guide', 'wireless', 'setup', 'compare', 'winter', 'classic', 'getting-started', 'returns',
  'gift', 'outdoor', 'limited', 'review', 'checkout', 'bundle', 'studio', 'travel'];

export function report(count, seed = 1) {
  const r = mulberry(seed), pick = (a) => a[Math.floor(r() * a.length)];
  const rows = new Array(count);
  for (let i = 0; i < count; i++) {
    const s = Math.floor(r() * r() * SOURCES.length), sessions = Math.floor(5 + 20000 * r() ** 6);
    const users = Math.ceil(sessions * (0.55 + 0.4 * r())), conversions = Math.floor(sessions * 0.08 * r());
    rows[i] = {
      id: i,
      path: `/${pick(SECTIONS)}/${pick(WORDS)}-${pick(WORDS)}/${i}`,
      source: SOURCES[s], medium: MEDIUMS[s], country: pick(COUNTRIES), device: r() < 0.55 ? 'mobile' : pick(DEVICES),
      day: Math.floor(r() * 90),
      users, sessions, views: Math.floor(sessions * (1 + 4 * r())),
      engagement: Math.round(r() * 10000) / 10000, seconds: Math.floor(r() * 400),
      conversions, revenue: Math.round(conversions * r() * 9000) / 100,
    };
  }
  return { generated: '2026-03-31T00:00:00Z', rows };
}

// What happened in one second of live traffic.
export function live(tick) {
  const r = mulberry(1000 + tick);
  return {
    tick, active: Math.floor(1200 + 300 * Math.sin(tick / 9) + 80 * r()),
    pages: Array.from({ length: 12 }, (_, i) => ({ path: `/${SECTIONS[i % SECTIONS.length]}/${WORDS[i]}`, users: Math.floor(10 + 200 * r()) })),
    events: Array.from({ length: 40 }, () => ({ id: Math.floor(r() * 100000), sessions: 1 + Math.floor(r() * 9) })),
  };
}
