// What people do in such an app beyond looking: pick dates in a calendar, filter in popovers, move and size
// columns, point at charts, open a row, print.
import { useDeferredValue, useMemo, useRef, useState } from 'react';
import { DndContext, PointerSensor, closestCenter, useSensor, useSensors } from '@dnd-kit/core';
import { SortableContext, arrayMove, horizontalListSortingStrategy, useSortable } from '@dnd-kit/sortable';
import { CSS } from '@dnd-kit/utilities';
import { flexRender, getCoreRowModel, getSortedRowModel, useReactTable } from '@tanstack/react-table';
import { useVirtualizer } from '@tanstack/react-virtual';
import { Dialog, DropdownMenu, Popover, Select, Slider, Switch, Tabs, Tooltip as Tip } from 'radix-ui';
import { DayPicker } from 'react-day-picker';
import 'react-day-picker/style.css';
import { Area, AreaChart, Bar, BarChart, Brush, CartesianGrid, Legend, Line, LineChart, ResponsiveContainer, Tooltip, XAxis, YAxis } from 'recharts';
import { COUNTRIES, DEVICES, useStore } from './store.js';

const whole = new Intl.NumberFormat('en-US'), money = new Intl.NumberFormat('en-US', { style: 'currency', currency: 'USD', maximumFractionDigits: 0 });
const MEASURES = { users: 'Users', sessions: 'Sessions', views: 'Views', revenue: 'Revenue' };
const COLORS = ['var(--accent)', '#12b5cb', '#e8710a'];
const FIRST = new Date(2026, 0, 1), dayOf = (date) => Math.round((date - FIRST) / 864e5);
const dateOf = (day) => new Date(2026, 0, 1 + day);
const short = (date) => date.toLocaleDateString('en-US', { month: 'short', day: 'numeric' });

function Dates({ range, setRange }) {
  const [draft, setDraft] = useState(range), [open, setOpen] = useState(false);
  return (
    <Popover.Root open={open} onOpenChange={(x) => { setOpen(x); setDraft(range); }}>
      <Popover.Trigger className="trigger">{short(range.from)} – {short(range.to)}</Popover.Trigger>
      <Popover.Portal>
        <Popover.Content className="pop" align="start" sideOffset={6} aria-label="Date range">
          <DayPicker mode="range" numberOfMonths={2} defaultMonth={FIRST} today={dateOf(20)} selected={draft} onSelect={(x) => setDraft(x ?? {})} disabled={{ after: dateOf(89) }} />
          <div className="foot"><Popover.Close className="plain">Cancel</Popover.Close>
            <button disabled={!draft?.from || !draft?.to} onClick={() => { setRange(draft); setOpen(false); }}>Apply</button></div>
          <Popover.Arrow className="arrow" />
        </Popover.Content>
      </Popover.Portal>
    </Popover.Root>
  );
}

function Countries({ chosen, setChosen }) {
  const [text, setText] = useState('');
  const found = COUNTRIES.filter((c) => c.toLowerCase().includes(text.toLowerCase()));
  return (
    <Popover.Root>
      <Popover.Trigger className="trigger">Country{chosen.length > 0 && <span className="badge">{chosen.length}</span>}</Popover.Trigger>
      <Popover.Portal>
        <Popover.Content className="pop narrow" align="start" sideOffset={6} aria-label="Countries">
          <input placeholder="Find a country" aria-label="Find a country" value={text} onChange={(e) => setText(e.target.value)} />
          <ul>{found.map((c) => <li key={c}><label><input type="checkbox" checked={chosen.includes(c)} onChange={() => setChosen(chosen.includes(c) ? chosen.filter((x) => x !== c) : [...chosen, c])} />{c}</label></li>)}</ul>
          {!found.length && <p className="wait">Nothing found</p>}
        </Popover.Content>
      </Popover.Portal>
    </Popover.Root>
  );
}

function Measure({ value, onChange }) {
  return (
    <Select.Root value={value} onValueChange={onChange}>
      <Select.Trigger className="trigger" aria-label="Measure"><Select.Value /><Select.Icon className="soft"> ▾</Select.Icon></Select.Trigger>
      <Select.Portal>
        <Select.Content className="pop list" position="popper" sideOffset={6}>
          <Select.Viewport>{Object.entries(MEASURES).map(([k, name]) => <Select.Item key={k} value={k} className="item"><Select.ItemText>{name}</Select.ItemText><Select.ItemIndicator>✓</Select.ItemIndicator></Select.Item>)}</Select.Viewport>
        </Select.Content>
      </Select.Portal>
    </Select.Root>
  );
}

function Columns({ table }) {
  return (
    <DropdownMenu.Root>
      <DropdownMenu.Trigger className="trigger">Columns ▾</DropdownMenu.Trigger>
      <DropdownMenu.Portal>
        <DropdownMenu.Content className="pop list" align="end" sideOffset={6}>
          <DropdownMenu.Label className="soft item">Show</DropdownMenu.Label>
          {table.getAllLeafColumns().filter((c) => c.getCanHide()).map((c) => (
            <DropdownMenu.CheckboxItem key={c.id} className="item" checked={c.getIsVisible()} onCheckedChange={(x) => c.toggleVisibility(!!x)} onSelect={(e) => e.preventDefault()}>
              {c.columnDef.header}<DropdownMenu.ItemIndicator>✓</DropdownMenu.ItemIndicator></DropdownMenu.CheckboxItem>
          ))}
          <DropdownMenu.Separator className="line" />
          <DropdownMenu.Item className="item" onSelect={() => { table.resetColumnVisibility(); table.resetColumnSizing(); table.resetColumnOrder(); }}>Reset</DropdownMenu.Item>
        </DropdownMenu.Content>
      </DropdownMenu.Portal>
    </DropdownMenu.Root>
  );
}

function Trend({ days, measure, stacked }) {
  return (
    <div className="chart tall" role="img" aria-label="Trend by device">
      <ResponsiveContainer>
        <AreaChart data={days} margin={{ top: 8, right: 16, bottom: 0, left: 8 }}>
          <defs>{DEVICES.map((d, i) => <linearGradient key={d} id={`fill-${d}`} x1="0" y1="0" x2="0" y2="1"><stop offset="5%" stopColor={COLORS[i]} stopOpacity={0.5} /><stop offset="95%" stopColor={COLORS[i]} stopOpacity={0.05} /></linearGradient>)}</defs>
          <CartesianGrid strokeDasharray="3 3" stroke="var(--line)" vertical={false} />
          <XAxis dataKey="name" minTickGap={30} tick={{ fill: 'var(--soft)', fontSize: 11 }} /><YAxis width={64} tick={{ fill: 'var(--soft)', fontSize: 11 }} tickFormatter={(v) => whole.format(v)} />
          <Tooltip formatter={(v) => whole.format(v)} isAnimationActive={false} contentStyle={{ background: 'var(--card)', border: '1px solid var(--line)', borderRadius: 8, boxShadow: '0 4px 14px rgb(0 0 0 / .18)' }} />
          <Legend verticalAlign="top" height={28} />
          {DEVICES.map((d, i) => <Area key={d} type="monotone" dataKey={d} stackId={stacked ? 'all' : d} stroke={COLORS[i]} strokeWidth={2} fill={`url(#fill-${d})`} isAnimationActive={false} />)}
          <Brush dataKey="name" height={22} stroke="var(--accent)" fill="var(--bg)" travellerWidth={8} />
        </AreaChart>
      </ResponsiveContainer>
      <p className="soft">{MEASURES[measure]} by device</p>
    </div>
  );
}

function ByCountry({ rows }) {
  return (
    <div className="chart tall" role="img" aria-label="Countries">
      <ResponsiveContainer>
        <BarChart data={rows} layout="vertical" margin={{ top: 8, right: 16, bottom: 0, left: 24 }}>
          <XAxis type="number" tick={{ fill: 'var(--soft)', fontSize: 11 }} tickFormatter={(v) => whole.format(v)} /><YAxis type="category" dataKey="name" width={84} tick={{ fill: 'var(--soft)', fontSize: 11 }} />
          <Tooltip cursor={{ fill: 'var(--odd)' }} isAnimationActive={false} formatter={(v) => whole.format(v)} />
          <Bar dataKey="value" fill="var(--accent)" radius={[0, 4, 4, 0]} isAnimationActive={false} />
        </BarChart>
      </ResponsiveContainer>
    </div>
  );
}

function Head({ header }) {
  const { column } = header, pinned = column.getIsPinned();
  const { attributes, listeners, setNodeRef, transform, transition, isDragging } = useSortable({ id: column.id, disabled: !!pinned });
  const style = { width: `calc(var(--w-${column.id}) * 1px)`, transform: CSS.Translate.toString(transform), transition, ...(isDragging && { opacity: 0.8, zIndex: 3 }), ...(pinned && { left: column.getStart('left') }) };
  return (
    <div ref={setNodeRef} role="columnheader" className={`${pinned ? 'pinned ' : ''}${column.columnDef.meta?.number ? 'num' : ''}`} style={style} aria-sort={{ asc: 'ascending', desc: 'descending' }[column.getIsSorted()] ?? 'none'}>
      <span {...(pinned ? {} : { ...attributes, ...listeners })} className="grip" onClick={column.getToggleSortingHandler()}>{column.columnDef.header}{{ asc: ' ▲', desc: ' ▼' }[column.getIsSorted()] ?? ''}</span>
      <i className={`sizer${column.getIsResizing() ? ' on' : ''}`} role="separator" aria-label={`Size ${column.columnDef.header}`} onMouseDown={header.getResizeHandler()} onDoubleClick={() => column.resetSize()} />
    </div>
  );
}

const number = (key, header, format = whole) => ({ id: key, accessorKey: key, header, size: 110, meta: { number: true }, cell: (c) => format.format(c.getValue()) });
const COLUMNS = [
  { id: 'path', accessorKey: 'path', header: 'Page', size: 260, enableHiding: false },
  { id: 'source', accessorKey: 'source', header: 'Source', size: 130 }, { id: 'country', accessorKey: 'country', header: 'Country', size: 130 }, { id: 'device', accessorKey: 'device', header: 'Device', size: 100 },
  number('users', 'Users'), number('sessions', 'Sessions'), number('views', 'Views'), number('conversions', 'Conversions'), number('revenue', 'Revenue', money),
];

function Pages({ rows, open }) {
  const [sorting, onSortingChange] = useState([{ id: 'revenue', desc: true }]), [columnOrder, setOrder] = useState(COLUMNS.map((c) => c.id));
  const table = useReactTable({ data: rows, columns: COLUMNS, state: { sorting, columnOrder }, initialState: { columnPinning: { left: ['path'] }, columnOrder: COLUMNS.map((c) => c.id) }, onSortingChange, onColumnOrderChange: setOrder,
    columnResizeMode: 'onChange', getCoreRowModel: getCoreRowModel(), getSortedRowModel: getSortedRowModel() });
  const sorted = table.getRowModel().rows, box = useRef(null);
  const virtual = useVirtualizer({ count: sorted.length, getScrollElement: () => box.current, estimateSize: () => 33, overscan: 6 });
  const sensors = useSensors(useSensor(PointerSensor, { activationConstraint: { distance: 6 } }));
  const headers = table.getHeaderGroups()[0].headers, sizes = {};
  for (const h of headers) sizes[`--w-${h.column.id}`] = h.getSize();
  const move = ({ active, over }) => { if (over && active.id !== over.id) setOrder((all) => arrayMove(all, all.indexOf(active.id), all.indexOf(over.id))); };
  const items = virtual.getVirtualItems(), total = useMemo(() => rows.reduce((n, r) => n + r.revenue, 0), [rows]);
  return (
    <section className="card report">
      <div className="title"><h2>Pages <small>{whole.format(rows.length)} rows</small></h2><Columns table={table} /></div>
      <DndContext sensors={sensors} collisionDetection={closestCenter} onDragEnd={move}>
        <div className="sheet" ref={box} role="table" aria-label="Pages by revenue" tabIndex={0} style={sizes}>
          <div className="line-row head" role="row" style={{ width: table.getTotalSize() }}>
            <SortableContext items={columnOrder} strategy={horizontalListSortingStrategy}>{headers.map((h) => <Head key={h.id} header={h} />)}</SortableContext>
          </div>
          <div style={{ height: virtual.getTotalSize(), width: table.getTotalSize(), position: 'relative' }}>
            {items.map((v) => (
              <div key={v.key} role="row" className="line-row" style={{ position: 'absolute', top: v.start, height: v.size }} onDoubleClick={() => open(sorted[v.index].original)}>
                {sorted[v.index].getVisibleCells().map((c) => { const pin = c.column.getIsPinned(); return <div key={c.id} role="cell" className={`${pin ? 'pinned ' : ''}${c.column.columnDef.meta?.number ? 'num' : ''}`} style={{ width: `calc(var(--w-${c.column.id}) * 1px)`, ...(pin && { left: c.column.getStart('left') }) }}>{flexRender(c.column.columnDef.cell, c.getContext())}</div>; })}
              </div>
            ))}
          </div>
          <div className="line-row sum" style={{ width: table.getTotalSize() }}><div className="pinned">Total revenue {money.format(total)}</div></div>
        </div>
      </DndContext>
    </section>
  );
}

function Detail({ row, close }) {
  const week = row && Array.from({ length: 14 }, (_, i) => ({ name: short(dateOf(i)), now: Math.round(row.sessions * (1 + Math.sin(i + row.id)) / 14), before: Math.round(row.sessions * (1 + Math.cos(i)) / 16) }));
  return (
    <Dialog.Root open={!!row} onOpenChange={(x) => { if (!x) close(); }}>
      <Dialog.Portal><Dialog.Overlay className="shade" />
        <Dialog.Content className="dialog" aria-describedby={undefined}>
          {row && <><Dialog.Title>{row.path}</Dialog.Title>
            <Tabs.Root defaultValue="trend"><Tabs.List className="tabs"><Tabs.Trigger value="trend">Trend</Tabs.Trigger><Tabs.Trigger value="facts">Facts</Tabs.Trigger></Tabs.List>
              <Tabs.Content value="trend"><LineChart width={520} height={220} data={week}><CartesianGrid stroke="var(--line)" strokeDasharray="3 3" /><XAxis dataKey="name" tick={{ fontSize: 11 }} /><YAxis tick={{ fontSize: 11 }} /><Line dataKey="now" stroke="var(--accent)" isAnimationActive={false} /><Line dataKey="before" stroke="#9aa0a6" strokeDasharray="5 5" dot={false} isAnimationActive={false} /></LineChart></Tabs.Content>
              <Tabs.Content value="facts"><dl>{Object.entries(row).map(([k, v]) => <div key={k}><dt>{k}</dt><dd>{String(v)}</dd></div>)}</dl></Tabs.Content></Tabs.Root>
            <Dialog.Close className="trigger">Close</Dialog.Close></>}
        </Dialog.Content></Dialog.Portal>
    </Dialog.Root>
  );
}

export function Analysis() {
  const all = useStore((s) => s.rows);
  const [range, setRange] = useState({ from: dateOf(0), to: dateOf(89) }), [chosen, setChosen] = useState([]), [measure, setMeasure] = useState('sessions');
  const [least, setLeast] = useState(0), [stacked, setStacked] = useState(true), [row, setRow] = useState(null);
  const floor = useDeferredValue(least);
  const rows = useMemo(() => {
    const from = dayOf(range.from), to = dayOf(range.to);
    return all.filter((r) => r.day >= from && r.day <= to && r.sessions >= floor && (!chosen.length || chosen.includes(r.country)));
  }, [all, range, chosen, floor]);
  const [days, countries] = useMemo(() => {
    const from = dayOf(range.from), to = dayOf(range.to), out = [], sums = new Map();
    for (let d = from; d <= to; d++) out.push({ name: short(dateOf(d)), ...Object.fromEntries(DEVICES.map((x) => [x, 0])) });
    for (const r of rows) { out[r.day - from][r.device] += Math.round(r[measure]); sums.set(r.country, (sums.get(r.country) ?? 0) + Math.round(r[measure])); }
    return [out, [...sums].map(([name, value]) => ({ name, value })).sort((a, b) => b.value - a.value)];
  }, [rows, measure, range]);
  return (
    <Tip.Provider delayDuration={0}>
      <div className="actions tools">
        <Dates range={range} setRange={setRange} /><Countries chosen={chosen} setChosen={setChosen} /><Measure value={measure} onChange={setMeasure} />
        <label className="slide">At least {whole.format(least)} sessions
          <Slider.Root className="slider" min={0} max={20000} step={500} value={[least]} onValueChange={([x]) => setLeast(x)}><Slider.Track><Slider.Range /></Slider.Track><Slider.Thumb aria-label="Fewest sessions" /></Slider.Root></label>
        <label className="slide">Stacked <Switch.Root className="switch" checked={stacked} onCheckedChange={setStacked}><Switch.Thumb /></Switch.Root></label>
        <Tip.Root><Tip.Trigger className="round" aria-label="About">?</Tip.Trigger><Tip.Portal><Tip.Content className="tip" sideOffset={6}>Sums over all pages that pass the filters<Tip.Arrow /></Tip.Content></Tip.Portal></Tip.Root>
      </div>
      <div className="charts"><section className="card"><h2>Trend</h2><Trend days={days} measure={measure} stacked={stacked} /></section><section className="card"><h2>Countries</h2><ByCountry rows={countries} /></section></div>
      <Pages rows={rows} open={setRow} />
      <Detail row={row} close={() => setRow(null)} />
    </Tip.Provider>
  );
}
