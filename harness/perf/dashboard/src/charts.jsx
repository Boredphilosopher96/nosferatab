import { useEffect, useMemo, useRef } from 'react';
import { Chart, registerables } from 'chart.js';
import * as echarts from 'echarts';
import uPlot from 'uplot';
import 'uplot/dist/uPlot.min.css';
import { options, useStore } from './store.js';

Chart.register(...registerables);
Chart.defaults.font.family = 'Inter';
Chart.defaults.animation = options.motion ? { duration: 400 } : false;
const COLORS = ['#1a73e8', '#12b5cb', '#e8710a', '#9334e6', '#f538a0', '#188038', '#f9ab00', '#5f6368'];
const DAY = 86400000, START = Date.UTC(2026, 0, 1);
export const dayName = (d) => new Date(START + d * DAY).toISOString().slice(5, 10);

export function EChart({ option, label }) {
  const at = useRef(null), chart = useRef(null);
  const dark = useStore((s) => s.dark);
  useEffect(() => {
    chart.current = echarts.init(at.current, dark ? 'dark' : null, { renderer: 'canvas' });
    const watch = new ResizeObserver(() => chart.current?.resize());
    watch.observe(at.current);
    return () => { watch.disconnect(); chart.current.dispose(); chart.current = null; };
  }, [dark]);
  useEffect(() => { chart.current.setOption({ animation: options.motion, backgroundColor: 'transparent', textStyle: { fontFamily: 'Inter' }, ...option }, true); }, [option, dark]);
  return <div className="chart" ref={at} role="img" aria-label={label} />;
}

export function Traffic() {
  const series = useStore((s) => s.series);
  const option = useMemo(() => {
    if (!series) return {};
    const line = (name, data, color, more) => ({ name, type: 'line', data: Array.from(data), showSymbol: false, itemStyle: { color }, lineStyle: { width: 2 }, ...more });
    return {
      grid: { left: 60, right: 60, top: 36, bottom: 50 }, legend: { top: 0 },
      tooltip: { trigger: 'axis', transitionDuration: 0 }, dataZoom: [{ type: 'inside' }],
      xAxis: { type: 'category', data: Array.from(series.users, (_, i) => dayName(series.from + i)) },
      yAxis: [{ type: 'value' }, { type: 'value', splitLine: { show: false } }],
      series: [line('Users', series.users, COLORS[0], { areaStyle: { opacity: 0.12 } }), line('Sessions', series.sessions, COLORS[1]),
        line('Revenue', series.revenue, COLORS[2], { yAxisIndex: 1, smooth: true })],
    };
  }, [series]);
  return <EChart option={option} label="Traffic by day" />;
}

export function Heat() {
  const heat = useStore((s) => s.heat);
  const option = useMemo(() => {
    if (!heat) return {};
    const cells = heat.flatMap((row, y) => row.map((v, x) => [x, y, v]));
    return {
      grid: { left: 40, right: 10, top: 10, bottom: 60 }, tooltip: {},
      xAxis: { type: 'category', data: Array.from({ length: 24 }, (_, i) => `${i}h`) },
      yAxis: { type: 'category', data: ['Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat', 'Sun'] },
      visualMap: { min: Math.min(...cells.map((c) => c[2])), max: Math.max(...cells.map((c) => c[2])), orient: 'horizontal', left: 'center', bottom: 0, inRange: { color: ['#e8f0fe', '#1a73e8', '#0b2a66'] } },
      series: [{ type: 'heatmap', data: cells }],
    };
  }, [heat]);
  return <EChart option={option} label="Sessions by hour" />;
}

export function Bars({ type, rows, label }) {
  const at = useRef(null), chart = useRef(null);
  const dark = useStore((s) => s.dark);
  useEffect(() => {
    chart.current = new Chart(at.current, {
      type, data: { labels: [], datasets: [{ label: 'Sessions', data: [], backgroundColor: COLORS }] },
      options: { responsive: true, maintainAspectRatio: false, plugins: { legend: { display: type === 'doughnut', position: 'right' } } },
    });
    return () => chart.current.destroy();
  }, [type]);
  useEffect(() => {
    const c = chart.current;
    c.data.labels = rows.map((r) => r[0]);
    c.data.datasets[0].data = rows.map((r) => r[1]);
    c.options.color = dark ? '#e8eaed' : '#3c4043';
    c.update();
  }, [rows, dark, type]);
  return <div className="chart"><canvas ref={at} role="img" aria-label={label} /></div>;
}

export function Live() {
  const at = useRef(null), chart = useRef(null);
  const active = useStore((s) => s.active);
  useEffect(() => {
    const size = () => ({ width: at.current.clientWidth, height: at.current.clientHeight - 30 });
    chart.current = new uPlot({
      ...size(), scales: { x: { time: false } }, legend: { show: true },
      series: [{ label: 'Second' }, { label: 'Active users', stroke: COLORS[0], fill: '#1a73e822', width: 2 }],
      axes: [{ font: '12px Inter' }, { font: '12px Inter' }],
    }, [[], []], at.current);
    const watch = new ResizeObserver(() => chart.current?.setSize(size()));
    watch.observe(at.current);
    return () => { watch.disconnect(); chart.current.destroy(); chart.current = null; };
  }, []);
  useEffect(() => { chart.current.setData([active.map((_, i) => i), active]); }, [active]);
  return <div className="chart" ref={at} role="img" aria-label="Active users now" />;
}

// A small line drawn by hand, as many apps do for sparklines.
export function Spark({ data, color }) {
  const at = useRef(null);
  useEffect(() => {
    const c = at.current, dpr = window.devicePixelRatio, w = c.clientWidth, h = c.clientHeight;
    c.width = w * dpr; c.height = h * dpr;
    const g = c.getContext('2d');
    g.scale(dpr, dpr);
    const top = Math.max(...data, 1), x = (i) => (i / Math.max(1, data.length - 1)) * w, y = (v) => h - 2 - (v / top) * (h - 4);
    g.beginPath();
    data.forEach((v, i) => (i ? g.lineTo(x(i), y(v)) : g.moveTo(x(i), y(v))));
    g.strokeStyle = color; g.lineWidth = 1.5; g.stroke();
    g.lineTo(w, h); g.lineTo(0, h); g.closePath();
    const fill = g.createLinearGradient(0, 0, 0, h);
    fill.addColorStop(0, `${color}55`); fill.addColorStop(1, `${color}00`);
    g.fillStyle = fill; g.fill();
  }, [data, color]);
  return <canvas className="spark" ref={at} aria-hidden="true" />;
}
