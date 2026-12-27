import { useDeferredValue, useState } from 'react'
import { useQuery } from '@tanstack/react-query'
import { api, money } from './api.js'

const hue = (name) => [...name].reduce((h, c) => (h * 31 + c.charCodeAt(0)) % 360, 7)

export function Customers() {
  const q = useQuery({ queryKey: ['customers'], queryFn: () => api('customers') })
  const [text, setText] = useState('')
  const wanted = useDeferredValue(text.toLowerCase())
  if (q.isPending) return <div className="splash" role="status">Loading…</div>
  const list = (q.data ?? []).filter((c) => c.name.toLowerCase().includes(wanted))
  return (
    <>
      <header><h1>Customers</h1><input type="search" placeholder="Find a customer" aria-label="Find a customer" value={text} onChange={(e) => setText(e.target.value)} /></header>
      <ul className="people">{list.map((c) => (
        <li key={c.id} className="card"><span className="face" style={{ background: `hsl(${hue(c.name)} 60% 45%)` }}>{c.name.split(' ').map((w) => w[0]).join('')}</span>
          <div><strong>{c.name}</strong><span>{c.city}</span></div><span className="number">{money(c.spent)}</span></li>))}</ul>
    </>
  )
}
