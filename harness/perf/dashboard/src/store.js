import { create } from 'zustand';
import { answer } from './totals.js';
import { SOURCES, COUNTRIES, DEVICES } from '../data.mjs';

export { SOURCES, COUNTRIES, DEVICES };
export const RANGES = { '7 days': 7, '28 days': 28, '90 days': 90 };
const params = new URLSearchParams(location.search);
export const options = {
  rows: Number(params.get('rows') ?? 100000),
  motion: params.get('motion') === '1',
};

// `?worker=0` does the sums on the page's own thread.
const here = { onmessage: null, postMessage(m) { const found = answer(m); if (found) setTimeout(() => this.onmessage({ data: found })); } };
const worker = params.get('worker') === '0' ? here : new Worker('worker.js');
let asked = 0;

export const useStore = create((set, get) => ({
  view: 'overview', range: '90 days', device: 'all', sources: [], text: '', dark: false,
  rows: [], visible: [], totals: null, series: null, bySource: [], byCountry: [], heat: null,
  state: 'loading', live: false, tick: 0, active: [], livePages: [], selected: new Set(), took: 0,

  setView: (view) => set({ view }),
  toggleDark: () => set((s) => ({ dark: !s.dark })),
  toggleRow: (id) => set((s) => {
    const selected = new Set(s.selected);
    if (!selected.delete(id)) selected.add(id);
    return { selected };
  }),
  filter: (change) => { set({ ...change, state: 'working' }); get().ask(); },
  ask: () => {
    const { range, device, sources, text } = get();
    worker.postMessage({ kind: 'filter', turn: ++asked, days: RANGES[range], device, sources, text });
  },
  load: async () => {
    const answer = await fetch(`/api/report?rows=${options.rows}`);
    const { rows } = await answer.json();
    set({ rows });
    worker.postMessage({ kind: 'rows', rows });
    get().ask();
  },
  setLive: (live) => set({ live }),
  step: async () => {
    const tick = get().tick + 1;
    set({ tick });
    const now = await (await fetch(`/api/live?tick=${tick}`)).json();
    const rows = get().rows.slice();
    for (const e of now.events) {
      const old = rows[e.id % rows.length];
      if (old) rows[old.id] = { ...old, sessions: old.sessions + e.sessions, views: old.views + 2 * e.sessions };
    }
    set((s) => ({ rows, active: [...s.active.slice(-299), now.active], livePages: now.pages }));
  },
}));

worker.onmessage = ({ data }) => {
  if (data.turn !== asked) return;
  const { turn, ...found } = data;
  useStore.setState({ ...found, state: 'ready' });
};
