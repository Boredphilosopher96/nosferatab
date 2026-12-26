import { useMemo } from 'react';
import { AllCommunityModule, ModuleRegistry, themeQuartz } from 'ag-grid-community';
import { AgGridReact } from 'ag-grid-react';
import { options, useStore } from './store.js';

ModuleRegistry.registerModules([AllCommunityModule]);
const theme = themeQuartz.withParams({ fontFamily: 'Inter', accentColor: '#1a73e8' });
const COLUMNS = [
  { field: 'path', pinned: 'left', width: 280, filter: true }, { field: 'source', filter: true }, { field: 'medium' }, { field: 'country', filter: true }, { field: 'device' },
  ...['users', 'sessions', 'views', 'seconds', 'conversions'].map((field) => ({ field, type: 'numericColumn', width: 130 })),
  { field: 'engagement', width: 140, valueFormatter: (p) => `${(p.value * 100).toFixed(1)}%`, cellStyle: (p) => ({ backgroundColor: `rgba(26, 115, 232, ${(p.value * 0.5).toFixed(2)})` }) },
  { field: 'revenue', type: 'numericColumn', valueFormatter: (p) => `$${p.value.toFixed(2)}` },
];
const BASE = { sortable: true, resizable: true, width: 150 };

export function Explorer() {
  const rows = useStore((s) => s.rows), visible = useStore((s) => s.visible);
  const data = useMemo(() => visible.map((i) => rows[i]), [rows, visible]);
  return (
    <section className="card explorer">
      <h2>Explorer</h2>
      <div className="grid-box">
        <AgGridReact theme={theme} rowData={data} columnDefs={COLUMNS} defaultColDef={BASE} getRowId={(p) => String(p.data.id)}
          animateRows={options.motion} rowSelection={{ mode: 'multiRow' }} />
      </div>
    </section>
  );
}
