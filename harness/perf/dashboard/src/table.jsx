import { memo, useMemo, useRef, useState } from 'react';
import { getCoreRowModel, getSortedRowModel, useReactTable, flexRender } from '@tanstack/react-table';
import { useVirtualizer } from '@tanstack/react-virtual';
import { useStore } from './store.js';

const whole = new Intl.NumberFormat('en-US'), money = new Intl.NumberFormat('en-US', { style: 'currency', currency: 'USD' });
const share = new Intl.NumberFormat('en-US', { style: 'percent', minimumFractionDigits: 1 });
const Device = memo(({ name }) => <span className={`tag ${name}`}><svg viewBox="0 0 16 16" width="12" height="12" aria-hidden="true"><rect x={name === 'mobile' ? 4 : 1} y="2" width={name === 'mobile' ? 8 : 14} height="11" rx="1.5" fill="none" stroke="currentColor" strokeWidth="1.5" /></svg>{name}</span>);
const Meter = ({ value }) => <span className="meter"><i style={{ width: `${value * 100}%` }} /><b>{share.format(value)}</b></span>;
const Pick = ({ id }) => {
  const on = useStore((s) => s.selected.has(id)), toggle = useStore((s) => s.toggleRow);
  return <input type="checkbox" checked={on} onChange={() => toggle(id)} aria-label={`Select row ${id}`} />;
};
const number = (key, header, size = 100) => ({ accessorKey: key, header, size, meta: { number: true }, cell: (c) => whole.format(c.getValue()) });
const COLUMNS = [
  { id: 'pick', header: '', size: 40, enableSorting: false, cell: (c) => <Pick id={c.row.original.id} /> },
  { accessorKey: 'path', header: 'Page', size: 300, cell: (c) => <a href={`#${c.getValue()}`}>{c.getValue()}</a> },
  { accessorKey: 'source', header: 'Source', size: 130, cell: (c) => <>{c.getValue()} <small>/ {c.row.original.medium}</small></> },
  { accessorKey: 'country', header: 'Country', size: 130 },
  { accessorKey: 'device', header: 'Device', size: 100, cell: (c) => <Device name={c.getValue()} /> },
  number('users', 'Users'), number('sessions', 'Sessions'), number('views', 'Views'),
  { accessorKey: 'engagement', header: 'Engagement', size: 140, cell: (c) => <Meter value={c.getValue()} /> },
  number('conversions', 'Conversions', 110),
  { accessorKey: 'revenue', header: 'Revenue', size: 120, meta: { number: true }, cell: (c) => money.format(c.getValue()) },
];

export function Report() {
  const rows = useStore((s) => s.rows), visible = useStore((s) => s.visible);
  const selected = useStore((s) => s.selected.size);
  const data = useMemo(() => visible.map((i) => rows[i]), [rows, visible]);
  const [sorting, setSorting] = useState([{ id: 'sessions', desc: true }]);
  const table = useReactTable({ data, columns: COLUMNS, state: { sorting }, onSortingChange: setSorting, getCoreRowModel: getCoreRowModel(), getSortedRowModel: getSortedRowModel() });
  const sorted = table.getRowModel().rows, box = useRef(null);
  const virtual = useVirtualizer({ count: sorted.length, getScrollElement: () => box.current, estimateSize: () => 36, overscan: 8 });
  return (
    <section className="card report">
      <h2>Pages <small>{whole.format(sorted.length)} rows, {selected} selected</small></h2>
      <div className="scroller" ref={box} role="table" aria-label="Pages" aria-rowcount={sorted.length} tabIndex={0}>
        <div className="row head" role="row" style={{ width: table.getTotalSize() }}>
          {table.getHeaderGroups()[0].headers.map((h) => (
            <div key={h.id} role="columnheader" className={h.column.columnDef.meta?.number ? 'num' : ''} style={{ width: h.getSize() }}
              aria-sort={{ asc: 'ascending', desc: 'descending' }[h.column.getIsSorted()] ?? 'none'} onClick={h.column.getToggleSortingHandler()}>
              {flexRender(h.column.columnDef.header, h.getContext())}{{ asc: ' ▲', desc: ' ▼' }[h.column.getIsSorted()] ?? ''}
            </div>
          ))}
        </div>
        <div style={{ height: virtual.getTotalSize(), width: table.getTotalSize(), position: 'relative' }}>
          {virtual.getVirtualItems().map((v) => {
            const row = sorted[v.index];
            return (
              <div key={v.key} role="row" aria-rowindex={v.index + 1} className={v.index % 2 ? 'row odd' : 'row'} style={{ position: 'absolute', top: 0, left: 0, height: v.size, transform: `translateY(${v.start}px)` }}>
                {row.getVisibleCells().map((c) => (
                  <div key={c.id} role="cell" className={c.column.columnDef.meta?.number ? 'num' : ''} style={{ width: c.column.getSize() }}>{flexRender(c.column.columnDef.cell, c.getContext())}</div>
                ))}
              </div>
            );
          })}
        </div>
      </div>
    </section>
  );
}
