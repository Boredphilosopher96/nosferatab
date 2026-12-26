import Highcharts from 'highcharts';
import { COLORS, NAMES, dots, series } from './data.js';

const make = (options) => {
  const c = document.getElementById('root').appendChild(document.createElement('div'));
  c.className = 'card';
  return Highcharts.chart(c.appendChild(document.createElement('div')), {
    ...options, credits: { enabled: false }, accessibility: { enabled: false }, colors: COLORS,
    chart: { width: 1170, height: 330, animation: false, style: { fontFamily: 'Inter' }, ...options.chart },
    plotOptions: { series: { animation: false, turboThreshold: 0, states: { inactive: { enabled: false } } }, ...options.plotOptions },
  });
};
const lines = (at) => { const rows = series(4000, at * 5); return NAMES.map((n) => ({ name: n, data: rows.map((r) => [r.t, r[n]]) })); };
const cloud = (at) => { const all = dots(2000, at); return NAMES.map((n, g) => ({ name: n, data: all.filter((d) => d.group === g).map((d) => [d.x, d.y]) })); };
const a = make({ title: { text: 'Visits by minute' }, xAxis: { type: 'datetime' }, tooltip: { shared: true, animation: false }, series: lines(0), chart: { type: 'line' } });
const b = make({ title: { text: 'Pages by time and views' }, series: cloud(0), chart: { type: 'scatter' }, plotOptions: { scatter: { marker: { radius: 3 } } } });
window.tick = (i) => {
  lines(i).forEach((s, k) => a.series[k].setData(s.data, false, false, false));
  cloud(i).forEach((s, k) => b.series[k].setData(s.data, false, false, false));
  a.redraw(false);
  b.redraw(false);
};
