import { useState } from 'react';
import { flushSync } from 'react-dom';
import { createRoot } from 'react-dom/client';
import { Area, AreaChart, Bar, BarChart, CartesianGrid, Legend, Line, LineChart, Scatter, ScatterChart, Tooltip, XAxis, YAxis } from 'recharts';
import { COLORS, NAMES, dots, series } from './data.js';

const time = (t) => new Date(t).toISOString().slice(11, 16);
let show;
function App() {
  const [at, set] = useState(0);
  show = set;
  const rows = series(2000, at * 5), few = rows.filter((_, i) => i % 40 === 0), points = dots(1000, at), still = { isAnimationActive: false };
  const axes = [<CartesianGrid key="g" strokeDasharray="3 3" stroke="#e5e7eb" />, <XAxis key="x" dataKey="t" tickFormatter={time} minTickGap={40} />, <YAxis key="y" />, <Tooltip key="t" labelFormatter={time} {...still} />];
  return <>
    <div className="card"><h2>Visits by minute</h2>
      <LineChart width={1170} height={280} data={rows}>{axes}<Legend />{NAMES.map((n, i) => <Line key={n} dataKey={n} stroke={COLORS[i]} dot={false} type="monotone" {...still} />)}</LineChart></div>
    <div className="card" style={{ display: 'flex' }}>
      <AreaChart width={390} height={260} data={rows}>
        <defs>{COLORS.map((c, i) => <linearGradient key={c} id={`f${i}`} x1="0" y1="0" x2="0" y2="1"><stop offset="5%" stopColor={c} stopOpacity={0.8} /><stop offset="95%" stopColor={c} stopOpacity={0.1} /></linearGradient>)}</defs>
        {axes}{NAMES.map((n, i) => <Area key={n} dataKey={n} stackId="1" stroke={COLORS[i]} fill={`url(#f${i})`} type="monotone" {...still} />)}</AreaChart>
      <BarChart width={390} height={260} data={few}>{axes}{NAMES.map((n, i) => <Bar key={n} dataKey={n} stackId="1" fill={COLORS[i]} {...still} />)}</BarChart>
      <ScatterChart width={390} height={260}><CartesianGrid /><XAxis type="number" dataKey="x" /><YAxis type="number" dataKey="y" /><Scatter data={points} fill={COLORS[0]} fillOpacity={0.5} {...still} /></ScatterChart></div>
  </>;
}
flushSync(() => createRoot(document.getElementById('root')).render(<App />));
window.tick = (i) => flushSync(() => show(i));
