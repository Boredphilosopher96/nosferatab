// Made-up numbers, the same on every load.
const SECTIONS = ['blog', 'docs', 'pricing', 'shop', 'support'];
const SOURCES = ['Direct', 'Search', 'Social', 'Email'];

function random(seed) {
  let s = seed;
  return () => {
    s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
    return s / 2 ** 32;
  };
}

const next = random(7);

export const ROWS = Array.from({ length: 10_000 }, (_, i) => {
  const visits = Math.floor(next() ** 3 * 50_000) + 1;
  return {
    id: i + 1,
    path: `/${SECTIONS[Math.floor(next() * SECTIONS.length)]}/page-${i + 1}`,
    source: SOURCES[Math.floor(next() * SOURCES.length)],
    visits,
    bounce: Math.round(next() * 100),
  };
});

// Visits on each of 60 days, from 1 September 2026.
const START = Date.UTC(2026, 8, 1) / 1000;
export const DAYS = Array.from({ length: 60 }, (_, i) => START + i * 86_400);
export const VISITS = DAYS.map((_, i) => Math.round(4000 + 1500 * Math.sin(i / 5) + 800 * next()));
