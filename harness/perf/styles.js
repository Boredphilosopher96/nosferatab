// Calls that charts, virtual tables and CSS-in-JS libraries make thousands of times. Runs in the page and
// answers microseconds per call, or milliseconds for the names that end in Ms. `sheets` has more style
// sheets to parse, by name, and `match` picks the calls whose name has a match.
(sheets, match = '') => {
  const out = {}, wanted = (name) => new RegExp(match).test(name);
  let sink = 0;
  const once = (f) => { const t = performance.now(); f(); return performance.now() - t; };
  // Doubles the count until a run is long enough for a coarse clock, then keeps the best of 5.
  const per = (name, f, reset) => {
    if (!wanted(name)) return;
    let n = 16;
    for (;;) {
      const t = once(() => { for (let i = 0; i < n; i++) f(i); });
      reset?.();
      if (t > 8 || n >= 1 << 22) break;
      n *= t > 1 ? Math.min(8, Math.ceil(10 / t)) : 8;
    }
    let best = Infinity;
    for (let k = 0; k < 5; k++) { best = Math.min(best, once(() => { for (let i = 0; i < n; i++) f(i); })); reset?.(); }
    out[name] = best * 1000 / n;
  };
  const make = (tag, cls, up) => { const e = document.createElement(tag); if (cls) e.className = cls; up?.appendChild(e); return e; };

  const base = document.head.appendChild(document.createElement('style'));
  let css = ':root{--fg:#123;--gap:4px;--w:120px;--x:0}.table{display:block;color:var(--fg)}.row{display:flex;height:28px;border-bottom:1px solid #ddd}.row:hover{background:#eee}.row.sel{background:#fc0}.cell{flex:none;width:var(--w);padding:0 var(--gap);overflow:hidden;white-space:nowrap}.cell.num{text-align:right}.on .bar{opacity:.5}.bar{position:absolute;left:0;top:0;width:8px;height:20px;transform:translateX(var(--x))}.chart{position:relative;height:200px}';
  for (let i = 0; i < 600; i++) css += `.u-${i}{margin-left:${i}px;color:rgb(${i % 255} 0 0)}.card-${i} > .title{font-size:${10 + i % 10}px}`;
  base.textContent = css;
  const root = make('div', 'app', document.body);
  const table = make('div', 'table', root);
  const rows = [];
  for (let r = 0; r < 200; r++) {
    const row = make('div', 'row', table);
    for (let c = 0; c < 8; c++) make('div', c > 2 ? 'cell num' : 'cell', row).textContent = `r${r}c${c}`;
    rows.push(row);
  }
  const chart = make('div', 'chart', root), bars = [];
  for (let i = 0; i < 200; i++) bars.push(make('div', 'bar', chart));
  const cells = [...table.querySelectorAll('.cell')], cell = cells[700], bar = bars[50], cs = getComputedStyle(cell);
  sink += table.offsetHeight;

  // Reads with nothing changed.
  per('getComputedStyle color', (i) => { sink += getComputedStyle(cells[i % 1600]).color.length; });
  per('getComputedStyle 8 values', (i) => {
    const s = getComputedStyle(cells[i % 1600]);
    sink += s.fontSize.length + s.fontFamily.length + s.lineHeight.length + s.paddingLeft.length + s.paddingRight.length + s.display.length + s.position.length + s.overflowX.length;
  });
  per('computed width', () => { sink += cs.width.length; });
  per('computed getPropertyValue', () => { sink += cs.getPropertyValue('border-bottom-color').length; });
  per('computed variable', () => { sink += cs.getPropertyValue('--gap').length; });
  per('getBoundingClientRect', (i) => { sink += cells[i % 1600].getBoundingClientRect().width; });
  per('offsetWidth', (i) => { sink += cells[i % 1600].offsetWidth; });

  // Inline styles, never read back as layout.
  per('style.transform =', (i) => { bars[i % 200].style.transform = `translate(${i % 977}px, 3px)`; });
  per('style.width =', (i) => { bars[i % 200].style.width = `${i % 977}px`; });
  per('style.color =', (i) => { bars[i % 200].style.color = i & 1 ? 'red' : '#00ff00'; });
  per('style.width same', () => { bar.style.width = '10px'; });
  per('style.width read', () => { sink += bar.style.width.length; });
  per('style.setProperty', (i) => { bars[i % 200].style.setProperty('--x', `${i % 977}px`); });
  per('style.getPropertyValue', () => { sink += bar.style.getPropertyValue('--x').length; });
  per('style 5 values', (i) => { const s = bars[i % 200].style; s.position = 'absolute'; s.left = `${i % 977}px`; s.top = `${i % 97}px`; s.width = '8px'; s.height = `${i % 199}px`; });
  per('style.cssText =', (i) => { bars[i % 200].style.cssText = `position: absolute; left: ${i % 977}px; top: 4px; width: 8px; height: 20px; opacity: 0.8`; });
  per('setAttribute style', (i) => { bars[i % 200].setAttribute('style', `left:${i % 977}px;top:4px;height:20px`); });

  // What React and its like do: every element is new, and gets its first style.
  const fresh = (name, count, set) => {
    if (!wanted(name)) return;
    let best = Infinity;
    for (let k = 0; k < 5; k++) {
      const list = make('div', 'list'), all = [];
      for (let i = 0; i < count; i++) all.push(make('div', 'row', list));
      root.appendChild(list);
      sink += list.offsetHeight;
      best = Math.min(best, once(() => { for (let i = 0; i < count; i++) set(all[i], i); }));
      list.remove();
      sink += root.offsetHeight;
    }
    out[name] = best * 1000 / count;
  };
  fresh('first style.color', 10000, (e, i) => { e.style.color = i & 1 ? 'red' : '#00ff00'; });
  fresh('first style 4 values', 10000, (e, i) => { const s = e.style; s.position = 'absolute'; s.top = `${i * 28}px`; s.height = '28px'; s.opacity = 0.5; });
  fresh('first style.border', 10000, (e, i) => { e.style.border = '1px solid red'; });
  per('style.opacity = number', (i) => { bars[i % 200].style.opacity = (i % 100) / 100; });
  per('style.border =', (i) => { bars[i % 200].style.border = i & 1 ? '1px solid red' : '2px solid blue'; });
  per('style.padding =', (i) => { bars[i % 200].style.padding = i & 1 ? '4px 8px' : '3px'; });
  per('style.width = empty', (i) => { bars[(i >> 1) % 200].style.width = i & 1 ? '' : '7px'; });

  // Classes.
  per('classList.toggle', (i) => { rows[i % 200].classList.toggle('sel'); });
  per('classList.contains', (i) => { sink += rows[i % 200].classList.contains('sel') ? 1 : 0; });
  per('classList.add remove', (i) => { const l = rows[i % 200].classList; l.add('a', 'b'); l.remove('a', 'b'); });
  per('className =', (i) => { rows[i % 200].className = i & 1 ? 'row sel' : 'row'; });

  // A change and then a question about it.
  per('set width, read computed', (i) => { bar.style.width = `${i % 977}px`; sink += getComputedStyle(bar).width.length; });
  per('set color, read computed', (i) => { bar.style.color = i & 1 ? 'red' : 'blue'; sink += getComputedStyle(bar).color.length; });
  per('set transform, read rect', (i) => { bar.style.transform = `translate(${i % 977}px, 3px)`; sink += bar.getBoundingClientRect().left; });
  per('toggle class, read computed', (i) => { rows[7].classList.toggle('sel'); sink += getComputedStyle(rows[7]).backgroundColor.length; });
  per('set variable, read computed', (i) => { bar.style.setProperty('--x', `${i % 977}px`); sink += getComputedStyle(bar).transform.length; });
  per('move 200 bars, read', (i) => { for (let k = 0; k < 200; k++) bars[k].style.transform = `translate(${(i + k) % 977}px, 3px)`; sink += bars[199].getBoundingClientRect().left; });
  per('variable on root, read', (i) => { document.documentElement.style.setProperty('--gap', `${i % 9}px`); sink += getComputedStyle(cell).paddingLeft.length; });
  per('class on root, read', () => { root.classList.toggle('on'); sink += getComputedStyle(bar).opacity.length; });

  // CSS-in-JS: rules go into one sheet, one at a time.
  const own = document.head.appendChild(document.createElement('style'));
  const clear = () => { own.textContent = ''; };
  let n = 0;
  const add = () => { const s = own.sheet; s.insertRule(`.css-${n++}{display:flex;align-items:center;padding:${n % 40}px 8px;color:rgba(0, 0, 0, 0.87);border-radius:4px;transition:background-color 250ms cubic-bezier(0.4, 0, 0.2, 1) 0ms}`, s.cssRules.length); };
  const fill = (count) => { clear(); for (let i = 0; i < count; i++) add(); sink += getComputedStyle(cell).color.length; };
  if (wanted('insertRule 2000')) out['insertRule 2000, Ms'] = Math.min(...[1, 2, 3].map(() => { clear(); return once(() => { for (let i = 0; i < 2000; i++) add(); sink += getComputedStyle(cell).color.length; }); }));
  if (wanted('insertRule and read')) fill(1000);
  if (wanted('insertRule and read')) out['insertRule and read, at 1000 rules'] = Math.min(...[1, 2, 3].map(() => once(() => { for (let i = 0; i < 100; i++) { add(); cell.className = `cell css-${n - 1}`; sink += getComputedStyle(cell).display.length; } }))) * 10;
  if (wanted('text nodes')) out['text nodes 300, read at the end, Ms'] = Math.min(...[1, 2, 3].map(() => { clear(); return once(() => { for (let i = 0; i < 300; i++) own.appendChild(document.createTextNode(`.t-${i}{color:red;padding:${i}px}`)); sink += getComputedStyle(cell).color.length; }); }));
  cell.className = 'cell num';
  own.remove();

  // Whole sheets, with the first style they give.
  for (const name in sheets) {
    if (!wanted(`sheet ${name}`)) continue;
    const t = [];
    for (let k = 0; k < 5; k++) {
      const s = document.createElement('style');
      s.textContent = `${sheets[name]}\n.never-${k}{color:red}`;
      t.push(once(() => { document.head.appendChild(s); sink += getComputedStyle(cell).color.length; }));
      s.remove();
      sink += getComputedStyle(cell).color.length;
    }
    out[`sheet ${name}, Ms`] = Math.min(...t);
  }
  root.remove();
  base.remove();
  document.documentElement.removeAttribute('style');
  out.sink = sink;
  return JSON.stringify(out);
}
