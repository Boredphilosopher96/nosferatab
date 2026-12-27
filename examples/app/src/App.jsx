import { useMemo, useState } from 'react';
import Chart from './Chart.jsx';
import Table from './Table.jsx';
import { ROWS } from './data.js';
import { slowFilter } from './slow.js';

function quickFilter(rows, text) {
  return rows.filter((row) => row.path.includes(text) || row.source.toLowerCase().includes(text));
}

export default function App({ slow }) {
  const [filter, setFilter] = useState('');
  const [sort, setSort] = useState({ key: 'id', down: false });
  const [status, setStatus] = useState('');

  const rows = useMemo(() => {
    const text = filter.trim().toLowerCase();
    const found = text ? (slow ? slowFilter : quickFilter)(ROWS, text) : [...ROWS];
    const { key, down } = sort;
    found.sort((a, b) => (a[key] < b[key] ? -1 : a[key] > b[key] ? 1 : 0) * (down ? -1 : 1));
    return found;
  }, [filter, sort, slow]);

  function exportRows() {
    const lines = rows.map((r) => [r.path, r.source, r.visits, r.bounce].join(','));
    const url = URL.createObjectURL(new Blob([['path,source,visits,bounce', ...lines].join('\n')], { type: 'text/csv' }));
    const link = document.createElement('a');
    link.href = url;
    link.download = 'pages.csv';
    link.click();
    URL.revokeObjectURL(url);
    setStatus(`Exported ${rows.length.toLocaleString('en-US')} rows`);
  }

  return (
    <main>
      <h1>Traffic</h1>
      <Chart />
      <div className="toolbar">
        <input type="search" aria-label="Filter pages" placeholder="Filter pages" value={filter} onChange={(e) => setFilter(e.target.value)} />
        <span className="count">{rows.length.toLocaleString('en-US')} pages</span>
        <span role="status">{status}</span>
        <button className="export" onClick={exportRows}>Export</button>
      </div>
      <Table rows={rows} sort={sort} onSort={(key) => setSort((s) => ({ key, down: s.key === key ? !s.down : key === 'visits' || key === 'bounce' }))} />
    </main>
  );
}
