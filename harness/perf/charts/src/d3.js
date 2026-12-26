import * as d3 from 'd3';
import { COLORS, NAMES, dots, series } from './data.js';

const W = 1170, H = 300, M = { top: 10, right: 20, bottom: 28, left: 46 };
function card(title) {
  const c = d3.select('#root').append('div').attr('class', 'card');
  c.append('h2').text(title);
  return { c, svg: c.append('svg').attr('width', W).attr('height', H).attr('viewBox', [0, 0, W, H]) };
}
const x = d3.scaleUtc().range([M.left, W - M.right]), y = d3.scaleLinear().range([H - M.bottom, M.top]);
const a = card('Visits by minute'), ax = a.svg.append('g').attr('transform', `translate(0,${H - M.bottom})`), ay = a.svg.append('g').attr('transform', `translate(${M.left},0)`);
const lines = a.svg.append('g').attr('fill', 'none').attr('stroke-width', 1.5).attr('stroke-linejoin', 'round');
const focus = a.svg.append('g').style('display', 'none');
focus.append('line').attr('y1', M.top).attr('y2', H - M.bottom).attr('stroke', '#6b7280').attr('stroke-dasharray', '4 2');
focus.selectAll('circle').data(NAMES).join('circle').attr('r', 4).attr('fill', '#fff').attr('stroke', (_, i) => COLORS[i]).attr('stroke-width', 2);
const tip = a.c.append('div').attr('class', 'tip').style('display', 'none');

const b = card('Pages by time and views'), bx = d3.scaleLinear().domain([-2, 102]).range([M.left, W - M.right]), by = d3.scaleLinear().domain([-30, 1030]).range([H - M.bottom, M.top]);
b.svg.append('g').attr('transform', `translate(0,${H - M.bottom})`).call(d3.axisBottom(bx));
b.svg.append('g').attr('transform', `translate(${M.left},0)`).call(d3.axisLeft(by));
const cloud = b.svg.append('g').attr('fill-opacity', 0.6).attr('stroke', '#fff').attr('stroke-width', 0.5);

let rows;
window.tick = (i) => {
  rows = series(5000, i * 5);
  x.domain(d3.extent(rows, (d) => d.t));
  y.domain([0, d3.max(rows, (d) => Math.max(...NAMES.map((n) => d[n])))]).nice();
  ax.call(d3.axisBottom(x));
  ay.call(d3.axisLeft(y)).call((g) => g.selectAll('.tick line').attr('x2', W - M.left - M.right).attr('stroke-opacity', 0.12));
  lines.selectAll('path').data(NAMES).join('path').attr('stroke', (_, k) => COLORS[k]).attr('d', (n) => d3.line((d) => x(d.t), (d) => y(d[n]))(rows));
  cloud.selectAll('circle').data(dots(5000, i), (d) => d.id).join('circle').attr('cx', (d) => bx(d.x)).attr('cy', (d) => by(d.y)).attr('r', (d) => d.r).attr('fill', (d) => COLORS[d.group]);
};
window.tick(0);
a.svg.on('pointermove', (e) => {
  const [px] = d3.pointer(e), row = rows[d3.bisector((d) => d.t).center(rows, +x.invert(px))];
  focus.style('display', null).attr('transform', `translate(${x(row.t)},0)`).selectAll('circle').attr('cy', (n) => y(row[n]));
  tip.style('display', null).style('left', `${x(row.t) + 24}px`).style('top', '60px').html(`<b>${new Date(row.t).toISOString().slice(11, 16)}</b>${NAMES.map((n) => `<div>${n}: ${row[n]}</div>`).join('')}`);
}).on('pointerleave', () => { focus.style('display', 'none'); tip.style('display', 'none'); });
cloud.on('mouseover', (e) => d3.select(e.target).attr('stroke', '#111').attr('stroke-width', 2)).on('mouseout', (e) => d3.select(e.target).attr('stroke', null).attr('stroke-width', null));
