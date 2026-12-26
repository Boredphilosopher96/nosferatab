import { useEffect, useRef, useState } from 'react';
import { createRoot } from 'react-dom/client';
import { Analysis } from './analysis.jsx';
import { Bars, Heat, Live, Spark, Traffic } from './charts.jsx';
import { Explorer } from './grid.jsx';
import { COUNTRIES, DEVICES, RANGES, SOURCES, useStore } from './store.js';
import { Report } from './table.jsx';
import './app.css';

const ICONS = {
  overview: 'M3 11l9-8 9 8v10h-6v-6H9v6H3z', realtime: 'M12 2a10 10 0 100 20 10 10 0 000-20zm1 5v5l4 2-1 2-5-3V7z',
  explorer: 'M3 3h18v4H3zM3 10h8v11H3zM14 10h7v11h-7z', segments: 'M12 3l9 16H3z', analysis: 'M4 20V10h4v10zM10 20V4h4v16zM16 20v-7h4v7z',
};
const Icon = ({ name }) => <svg viewBox="0 0 24 24" width="20" height="20" aria-hidden="true"><path d={ICONS[name]} fill="currentColor" /></svg>;
const compact = new Intl.NumberFormat('en-US', { notation: 'compact', maximumFractionDigits: 1 });

function Side() {
  const view = useStore((s) => s.view), setView = useStore((s) => s.setView);
  return (
    <nav aria-label="Main"><h1>Pulse</h1>
      {Object.keys(ICONS).map((v) => <button key={v} className={v === view ? 'on' : ''} aria-current={v === view ? 'page' : undefined} onClick={() => setView(v)}><Icon name={v} />{v[0].toUpperCase() + v.slice(1)}</button>)}
    </nav>
  );
}

function RangeMenu() {
  const [open, setOpen] = useState(false), range = useStore((s) => s.range), filter = useStore((s) => s.filter), at = useRef(null);
  useEffect(() => {
    if (!open) return undefined;
    const close = (e) => { if (!at.current.contains(e.target)) setOpen(false); };
    document.addEventListener('pointerdown', close);
    return () => document.removeEventListener('pointerdown', close);
  }, [open]);
  return (
    <div className="menu" ref={at}>
      <button aria-haspopup="menu" aria-expanded={open} onClick={() => setOpen(!open)}>Last {range} ▾</button>
      {open && <div role="menu">{Object.keys(RANGES).map((r) => <button key={r} role="menuitem" onClick={() => { setOpen(false); filter({ range: r }); }}>Last {r}</button>)}</div>}
    </div>
  );
}

function Bar() {
  const s = useStore(), [text, setText] = useState('');
  useEffect(() => {
    if (text === s.text) return undefined;
    const t = setTimeout(() => s.filter({ text }), 150);
    return () => clearTimeout(t);
  }, [text]);
  const toggle = (x) => s.filter({ sources: s.sources.includes(x) ? s.sources.filter((y) => y !== x) : [...s.sources, x] });
  return (
    <header>
      <input type="text" placeholder="Search pages" aria-label="Search pages" value={text} onChange={(e) => setText(e.target.value)} />
      <div className="chips" role="group" aria-label="Sources">{SOURCES.map((x) => <button key={x} aria-pressed={s.sources.includes(x)} onClick={() => toggle(x)}>{x}</button>)}</div>
      <div className="chips" role="group" aria-label="Devices">{['all', ...DEVICES].map((d) => <button key={d} aria-pressed={s.device === d} onClick={() => s.filter({ device: d })}>{d}</button>)}</div>
      <button onClick={s.toggleDark} aria-pressed={s.dark}>Dark</button>
      <RangeMenu />
      <output aria-live="polite">{s.state}</output>
    </header>
  );
}

const CARDS = [['users', 'Users', '#1a73e8'], ['sessions', 'Sessions', '#12b5cb'], ['views', 'Views', '#9334e6'], ['conversions', 'Conversions', '#e8710a'], ['revenue', 'Revenue', '#188038']];
function Totals() {
  const totals = useStore((s) => s.totals), series = useStore((s) => s.series);
  return (
    <div className="totals">{CARDS.map(([key, name, color]) => (
      <article className="card" key={key}><h3>{name}</h3><strong>{totals ? compact.format(totals[key]) : '–'}</strong>
        <Spark data={Array.from(series?.[key] ?? series?.sessions ?? [])} color={color} /></article>
    ))}</div>
  );
}

const Card = ({ title, children }) => <section className="card"><h2>{title}</h2>{children}</section>;

// Draws its content only once it comes near the window.
function Lazy({ title, children }) {
  const at = useRef(null), [seen, setSeen] = useState(false);
  useEffect(() => {
    const watch = new IntersectionObserver((e) => { if (e.some((x) => x.isIntersecting)) { setSeen(true); watch.disconnect(); } }, { rootMargin: '100px' });
    watch.observe(at.current);
    return () => watch.disconnect();
  }, []);
  return <section className="card lazy" ref={at}><h2>{title}</h2>{seen ? children : <p className="wait">Not loaded yet</p>}</section>;
}

function Overview() {
  const bySource = useStore((s) => s.bySource), byCountry = useStore((s) => s.byCountry);
  return (
    <>
      <Totals />
      <div className="charts">
        <section className="card wide"><h2>Traffic</h2><Traffic /></section>
        <Card title="Sources"><Bars type="doughnut" rows={bySource} label="Sessions by source" /></Card>
      </div>
      <Report />
      <div className="charts even">
        <Lazy title="Countries"><Bars type="bar" rows={byCountry} label="Sessions by country" /></Lazy>
        <Lazy title="Hours"><Heat /></Lazy>
      </div>
    </>
  );
}

function Realtime() {
  const live = useStore((s) => s.live), setLive = useStore((s) => s.setLive), step = useStore((s) => s.step);
  const pages = useStore((s) => s.livePages), tick = useStore((s) => s.tick);
  useEffect(() => {
    if (!live) return undefined;
    const t = setInterval(step, 100);
    return () => clearInterval(t);
  }, [live]);
  const top = Math.max(1, ...pages.map((p) => p.users));
  return (
    <>
      <div className="actions"><button aria-pressed={live} onClick={() => setLive(!live)}>{live ? 'Pause' : 'Go live'}</button><button onClick={step}>Next second</button><span>Second {tick}</span></div>
      <div className="charts"><section className="card wide"><h2>Active users</h2><Live /></section>
        <Card title="Pages now"><ul className="bars">{pages.map((p) => <li key={p.path}><i style={{ width: `${(100 * p.users) / top}%` }} /><span>{p.path}</span><b>{p.users}</b></li>)}</ul></Card></div>
      <Report />
    </>
  );
}

// Many small parts that all follow the same store, so that one filter draws all of them again.
function Segments() {
  const rows = useStore((s) => s.rows), visible = useStore((s) => s.visible);
  return (
    <div className="segments">{COUNTRIES.flatMap((c) => DEVICES.map((d) => <Segment key={c + d} country={c} device={d} rows={rows} visible={visible} />))}</div>
  );
}
function Segment({ country, device, rows, visible }) {
  const days = new Array(90).fill(0), pages = [];
  for (const i of visible) { const r = rows[i]; if (r.country === country && r.device === device) { days[r.day] += r.sessions; if (pages.length < 8) pages.push(r); } }
  return (
    <article className="card"><h3>{country} <small>{device}</small></h3><Spark data={days} color="#1a73e8" />
      <table><thead><tr><th>Page</th><th>Users</th><th>Views</th></tr></thead><tbody>{pages.map((p) => <tr key={p.id}><td>{p.path}</td><td>{p.users}</td><td>{p.views}</td></tr>)}</tbody></table>
    </article>
  );
}

const VIEWS = { overview: Overview, realtime: Realtime, explorer: Explorer, segments: Segments, analysis: Analysis };
function App() {
  const view = useStore((s) => s.view), dark = useStore((s) => s.dark), load = useStore((s) => s.load);
  useEffect(() => { load(); }, []);
  useEffect(() => { document.documentElement.dataset.theme = dark ? 'dark' : 'light'; }, [dark]);
  const View = VIEWS[view];
  return <div className="app"><Side /><div className="page"><Bar /><main><View /></main></div></div>;
}
createRoot(document.getElementById('root')).render(<App />);
