import { useMemo, useState } from 'react'
import { Link } from 'react-router'
import { Dialog } from 'radix-ui'
import { useMutation, useQuery, useQueryClient } from '@tanstack/react-query'
import { flexRender, getCoreRowModel, getFilteredRowModel, getPaginationRowModel, getSortedRowModel, useReactTable } from '@tanstack/react-table'
import { api, money } from './api.js'

const RELEASE_B = import.meta.env.VITE_RELEASE === 'b'

export function Orders() {
  const client = useQueryClient()
  const q = useQuery({ queryKey: ['orders'], queryFn: () => api('orders') })
  const [text, setText] = useState('')
  const [status, setStatus] = useState('')
  const [sorting, setSorting] = useState([])
  const [open, setOpen] = useState(null)
  const pay = useMutation({ mutationFn: (id) => api('orders/pay', { id }), onSuccess: async () => { await client.invalidateQueries({ queryKey: ['orders'] }); setOpen(null) } })
  const data = useMemo(() => (q.data ?? []).filter((o) => !status || o.status === status), [q.data, status])
  const columns = useMemo(() => [
    { accessorKey: 'id', header: 'Order' },
    { accessorKey: 'customer', header: 'Customer' },
    { accessorKey: 'date', header: 'Date' },
    { accessorKey: 'status', header: 'Status', cell: (c) => <span className={`tag ${c.getValue()}`}>{c.getValue()}</span> },
    ...(RELEASE_B ? [{ accessorKey: 'channel', header: 'Channel' }] : []),
    { accessorKey: 'total', header: 'Total', cell: (c) => <span className="number">{money(c.getValue())}</span> },
  ], [])
  const table = useReactTable({
    data, columns, state: { globalFilter: text, sorting }, onSortingChange: setSorting, initialState: { pagination: { pageSize: 25 } },
    getCoreRowModel: getCoreRowModel(), getSortedRowModel: getSortedRowModel(), getFilteredRowModel: getFilteredRowModel(), getPaginationRowModel: getPaginationRowModel(),
  })
  if (q.isPending) return <div className="splash" role="status">Loading…</div>
  if (q.isError) return <div className="failed" role="alert"><p>Couldn’t load the orders.</p><button onClick={() => q.refetch()}>Try again</button></div>
  const found = table.getFilteredRowModel().rows
  const save = () => {
    const url = URL.createObjectURL(new Blob([['id,customer,total', ...found.map((r) => `${r.original.id},${r.original.customer},${r.original.total}`)].join('\n')], { type: 'text/csv' }))
    Object.assign(document.createElement('a'), { href: url, download: 'orders.csv' }).click()
    URL.revokeObjectURL(url)
  }
  return (
    <>
      <header><h1>Orders</h1><div className="row"><button onClick={save}>Export</button><Link className="button main" to="/orders/new">New order</Link></div></header>
      <div className="row filters">
        <input type="search" placeholder="Search orders" aria-label="Search orders" value={text} onChange={(e) => setText(e.target.value)} />
        <select aria-label="Status" value={status} onChange={(e) => setStatus(e.target.value)}><option value="">All</option><option>paid</option><option>open</option><option>late</option></select>
        <span className="count">{found.length} orders</span>
      </div>
      <div className="card flush"><table>
        <thead>{table.getHeaderGroups().map((g) => <tr key={g.id}>{g.headers.map((h) => (
          <th key={h.id} aria-sort={{ asc: 'ascending', desc: 'descending' }[h.column.getIsSorted()] ?? 'none'}><button className="quiet" onClick={h.column.getToggleSortingHandler()}>{flexRender(h.column.columnDef.header, h.getContext())}</button></th>))}</tr>)}</thead>
        <tbody>{table.getRowModel().rows.map((r) => <tr key={r.id} onClick={() => setOpen(r.original)}>{r.getVisibleCells().map((c) => <td key={c.id}>{flexRender(c.column.columnDef.cell, c.getContext())}</td>)}</tr>)}</tbody>
      </table></div>
      <div className="row pages"><button disabled={!table.getCanPreviousPage()} onClick={() => table.previousPage()}>Previous</button><span>Page {table.getState().pagination.pageIndex + 1} of {Math.max(1, table.getPageCount())}</span><button disabled={!table.getCanNextPage()} onClick={() => table.nextPage()}>Next</button></div>
      <Dialog.Root open={!!open} onOpenChange={(is) => !is && setOpen(null)}>
        <Dialog.Portal><Dialog.Overlay className="veil" />
          <Dialog.Content className="dialog card" aria-describedby={undefined}>
            <Dialog.Title>Order {open?.id}</Dialog.Title>
            <dl><dt>Customer</dt><dd>{open?.customer}</dd><dt>Date</dt><dd>{open?.date}</dd><dt>Status</dt><dd>{open?.status}</dd><dt>Total</dt><dd>{money(open?.total ?? 0)}</dd></dl>
            <div className="row"><Dialog.Close>Close</Dialog.Close>{open?.status !== 'paid' && <button className="main" disabled={pay.isPending} onClick={() => pay.mutate(open.id)}>Mark as paid</button>}</div>
          </Dialog.Content>
        </Dialog.Portal>
      </Dialog.Root>
    </>
  )
}
