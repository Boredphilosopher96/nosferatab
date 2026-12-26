import { useMemo, useState } from 'react';
import { flushSync } from 'react-dom';
import { createRoot } from 'react-dom/client';
import { AxisBottom, AxisLeft } from '@visx/axis';
import { curveMonotoneX } from '@visx/curve';
import { localPoint } from '@visx/event';
import { LinearGradient } from '@visx/gradient';
import { GridRows } from '@visx/grid';
import { Group } from '@visx/group';
import { scaleLinear, scaleUtc } from '@visx/scale';
import { AreaClosed, Bar, Circle, LinePath } from '@visx/shape';
import { COLORS, NAMES, dots, series } from './data.js';

const W = 1170, H = 300, L = 46, B = 28;
let show;
function Lines({ rows }) {
  const [near, setNear] = useState(null);
  const x = useMemo(() => scaleUtc({ domain: [rows[0].t, rows.at(-1).t], range: [L, W - 20] }), [rows]);
  const y = useMemo(() => scaleLinear({ domain: [0, 1000], range: [H - B, 10] }), []);
  const move = (e) => {
    const p = localPoint(e);
    if (p) setNear(rows[Math.max(0, Math.min(rows.length - 1, Math.round((+x.invert(p.x) - rows[0].t) / 60000)))]);
  };
  return <svg width={W} height={H}>
    {NAMES.map((n, i) => <LinearGradient key={n} id={`g${i}`} from={COLORS[i]} to={COLORS[i]} fromOpacity={0.35} toOpacity={0} />)}
    <GridRows scale={y} left={L} width={W - L - 20} stroke="#e5e7eb" />
    {NAMES.map((n, i) => <Group key={n}>
      <AreaClosed data={rows} x={(d) => x(d.t)} y={(d) => y(d[n])} yScale={y} fill={`url(#g${i})`} curve={curveMonotoneX} />
      <LinePath data={rows} x={(d) => x(d.t)} y={(d) => y(d[n])} stroke={COLORS[i]} strokeWidth={1.5} curve={curveMonotoneX} /></Group>)}
    <AxisBottom top={H - B} scale={x} /><AxisLeft left={L} scale={y} />
    <Bar x={L} y={10} width={W - L - 20} height={H - B - 10} fill="transparent" onPointerMove={move} onPointerLeave={() => setNear(null)} />
    {near && <g pointerEvents="none"><line x1={x(near.t)} x2={x(near.t)} y1={10} y2={H - B} stroke="#6b7280" strokeDasharray="4 2" />
      {NAMES.map((n, i) => <circle key={n} cx={x(near.t)} cy={y(near[n])} r={4} fill={COLORS[i]} stroke="#fff" strokeWidth={2} />)}
      <text x={x(near.t) + 8} y={24} fontSize={12}>{NAMES.map((n) => `${n} ${near[n]}`).join('  ')}</text></g>}
  </svg>;
}
function Cells({ at }) {
  const [on, setOn] = useState(-1);
  return <svg width={W} height={H}>{dots(2400, at).map((d) => {
    const c = d.id % 80, r = Math.floor(d.id / 80);
    return <g key={d.id} transform={`translate(${c * 14.5},${r * 10})`} onMouseEnter={() => setOn(d.id)}>
      <rect width={13} height={8.5} rx={2} fill={COLORS[0]} opacity={0.1 + 0.9 * d.y / 1100} stroke={on === d.id ? '#111' : 'none'} />
      {d.r > 5 && <Circle cx={6.5} cy={4.25} r={1.5} fill="#fff" />}</g>;
  })}</svg>;
}
function App() {
  const [at, set] = useState(0);
  show = set;
  const rows = useMemo(() => series(3000, at * 5), [at]);
  return <><div className="card"><h2>Visits by minute</h2><Lines rows={rows} /></div><div className="card"><h2>Views by hour and page</h2><Cells at={at} /></div></>;
}
flushSync(() => createRoot(document.getElementById('root')).render(<App />));
window.tick = (i) => flushSync(() => show(i));
