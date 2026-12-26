import { lazy, Suspense } from 'react'
import { Navigate, NavLink, Outlet, Route, Routes, useNavigate } from 'react-router'
import { useQuery, useQueryClient } from '@tanstack/react-query'
import { api } from './api.js'
import { Login } from './Login.jsx'
import { Orders } from './Orders.jsx'
import { NewOrder } from './NewOrder.jsx'
import { Customers } from './Customers.jsx'
import { Settings } from './Settings.jsx'

const Overview = lazy(() => import('./Overview.jsx'))

const Icon = ({ d }) => <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true"><path d={d} /></svg>
const LINKS = [
  ['/', 'Overview', 'M4 19V9m6 10V5m6 14v-7m4 7H2'],
  ['/orders', 'Orders', 'M6 3h12l2 6v12H4V9l2-6zM4 9h16M9 13h6'],
  ['/customers', 'Customers', 'M12 12a4 4 0 1 0 0-8 4 4 0 0 0 0 8zM4 21c0-4 4-6 8-6s8 2 8 6'],
  ['/settings', 'Settings', 'M4 7h10m4 0h2M4 17h2m4 0h10M16 5v4M8 15v4'],
]

function Shell() {
  const me = useQuery({ queryKey: ['me'], queryFn: () => api('me') })
  const go = useNavigate(), client = useQueryClient()
  if (me.isPending) return <div className="splash" role="status">Loading…</div>
  if (me.isError) return <Navigate to="/login" replace />
  const leave = async () => { await api('logout', {}); client.clear(); go('/login') }
  return (
    <div className="shell">
      <aside>
        <div className="brand"><span className="logo">L</span>Ledgerline</div>
        <nav aria-label="Main">
          {LINKS.map(([to, name, d]) => <NavLink key={to} to={to} end={to === '/'}><Icon d={d} />{name}</NavLink>)}
        </nav>
        <div className="who"><strong>{me.data.name}</strong><span>{me.data.email}</span><button className="quiet" onClick={leave}>Sign out</button></div>
      </aside>
      <main><Suspense fallback={<div className="splash" role="status">Loading…</div>}><Outlet context={me.data} /></Suspense></main>
    </div>
  )
}

export const App = () => (
  <Routes>
    <Route path="/login" element={<Login />} />
    <Route element={<Shell />}>
      <Route index element={<Overview />} />
      <Route path="orders" element={<Orders />} />
      <Route path="orders/new" element={<NewOrder />} />
      <Route path="customers" element={<Customers />} />
      <Route path="settings" element={<Settings />} />
      <Route path="*" element={<h1>Not found</h1>} />
    </Route>
  </Routes>
)
