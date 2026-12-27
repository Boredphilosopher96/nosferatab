import { useState } from 'react'
import { useQuery } from '@tanstack/react-query'
import { Area, AreaChart, Bar, BarChart, CartesianGrid, Legend, ResponsiveContainer, Tooltip, XAxis, YAxis } from 'recharts'
import { api, money } from './api.js'

const RANGES = [['7', '7 days'], ['30', '30 days'], ['90', '90 days']]

export default function Overview() {
  const [days, setDays] = useState('30')
  const q = useQuery({ queryKey: ['overview', days], queryFn: () => api(`overview?days=${days}`), placeholderData: (old) => old })
  if (q.isPending) return <div className="splash" role="status">Loading…</div>
  if (q.isError) return <div className="failed" role="alert"><p>Couldn’t load the overview.</p><button onClick={() => q.refetch()}>Try again</button></div>
  const { cards, series, channels } = q.data
  return (
    <>
      <header><h1>Overview</h1>
        <div className="segments" role="group" aria-label="Range">
          {RANGES.map(([v, name]) => <button key={v} aria-pressed={days === v} onClick={() => setDays(v)}>{name}</button>)}
        </div>
      </header>
      <section className="kpis" aria-label="Key figures">
        {cards.map((c) => <article key={c.name} className="card"><h2>{c.name}</h2><p className="figure">{c.isMoney ? money(c.value) : c.value.toLocaleString('en-US')}</p><p className={c.change < 0 ? 'down' : 'up'}>{c.change < 0 ? '▼' : '▲'} {Math.abs(c.change)}%</p></article>)}
      </section>
      <section className="card chart" aria-label="Revenue"><h2>Revenue</h2>
        <ResponsiveContainer width="100%" height={260}>
          <AreaChart data={series} margin={{ left: 8, right: 8, top: 8 }}>
            <defs><linearGradient id="fill" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stopColor="var(--accent)" stopOpacity={0.35} /><stop offset="1" stopColor="var(--accent)" stopOpacity={0} /></linearGradient></defs>
            <CartesianGrid stroke="var(--line)" vertical={false} />
            <XAxis dataKey="day" tickLine={false} minTickGap={24} /><YAxis tickLine={false} axisLine={false} tickFormatter={(v) => `$${v / 100000}k`} />
            <Tooltip formatter={(v) => money(v)} isAnimationActive={false} />
            <Area dataKey="revenue" stroke="var(--accent)" strokeWidth={2} fill="url(#fill)" />
          </AreaChart>
        </ResponsiveContainer>
      </section>
      <section className="card chart" aria-label="Channels"><h2>Orders by channel</h2>
        <ResponsiveContainer width="100%" height={220}>
          <BarChart data={channels}><CartesianGrid stroke="var(--line)" vertical={false} /><XAxis dataKey="name" tickLine={false} /><YAxis tickLine={false} axisLine={false} /><Legend />
            <Bar dataKey="new" name="New customers" stackId="a" fill="var(--accent)" /><Bar dataKey="returning" name="Returning" stackId="a" fill="var(--second)" radius={[4, 4, 0, 0]} />
          </BarChart>
        </ResponsiveContainer>
      </section>
    </>
  )
}
