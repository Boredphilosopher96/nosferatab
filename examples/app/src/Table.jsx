import { useVirtualizer } from '@tanstack/react-virtual';
import { useRef } from 'react';

const COLUMNS = [
  { key: 'path', name: 'Page' },
  { key: 'source', name: 'Source' },
  { key: 'visits', name: 'Visits', number: true },
  { key: 'bounce', name: 'Bounce', number: true },
];

const show = (row, { key }) => (key === 'visits' ? row.visits.toLocaleString('en-US') : key === 'bounce' ? `${row.bounce}%` : row[key]);

export default function Table({ rows, sort, onSort }) {
  const box = useRef(null);
  const virtual = useVirtualizer({ count: rows.length, getScrollElement: () => box.current, estimateSize: () => 32, overscan: 4 });

  return (
    <div className="table" role="table" aria-label="Pages" aria-rowcount={rows.length + 1} ref={box}>
      <div className="row head" role="row">
        {COLUMNS.map((c) => (
          <div key={c.key} role="columnheader" className={c.number && 'number'} aria-sort={sort.key === c.key ? (sort.down ? 'descending' : 'ascending') : 'none'}>
            <button onClick={() => onSort(c.key)}>{c.name}</button>
          </div>
        ))}
      </div>
      <div role="rowgroup" style={{ height: virtual.getTotalSize(), position: 'relative' }}>
        {virtual.getVirtualItems().map((item) => (
          <div key={item.key} className="row" role="row" aria-rowindex={item.index + 2} style={{ transform: `translateY(${item.start}px)`, position: 'absolute' }}>
            {COLUMNS.map((c) => (
              <div key={c.key} role="cell" className={c.number && 'number'}>{show(rows[item.index], c)}</div>
            ))}
          </div>
        ))}
      </div>
    </div>
  );
}
