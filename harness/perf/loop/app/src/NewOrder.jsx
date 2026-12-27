import { useState } from 'react'
import { useNavigate } from 'react-router'
import { useMutation, useQueryClient } from '@tanstack/react-query'
import { api, money } from './api.js'

const check = (v) => ({
  ...(v.customer.trim() ? {} : { customer: 'Enter a customer' }),
  ...(/^\d+$/.test(v.quantity) && +v.quantity > 0 ? {} : { quantity: 'Enter a whole number above 0' }),
  ...(+v.price > 0 ? {} : { price: 'Enter a price' }),
})

export function NewOrder() {
  const [v, setV] = useState({ customer: '', quantity: '1', price: '', note: '', isRush: false })
  const [tried, setTried] = useState(false)
  const go = useNavigate(), client = useQueryClient()
  const save = useMutation({ mutationFn: (order) => api('orders/add', order), onSuccess: async () => { await client.invalidateQueries({ queryKey: ['orders'] }); go('/orders') } })
  const bad = check(v), total = Math.round((+v.quantity || 0) * (+v.price || 0) * 100 * (v.isRush ? 1.1 : 1))
  const field = (name, label, more) => (
    <label>{label}<input name={name} value={v[name]} aria-invalid={tried && !!bad[name]} onChange={(e) => setV({ ...v, [name]: e.target.value })} {...more} />
      {tried && bad[name] && <span className="problem">{bad[name]}</span>}</label>)
  return (
    <>
      <header><h1>New order</h1></header>
      <form className="card fields" noValidate onSubmit={(e) => { e.preventDefault(); setTried(true); if (!Object.keys(bad).length) save.mutate({ customer: v.customer, total }) }}>
        {field('customer', 'Customer')}
        <div className="row">{field('quantity', 'Quantity', { inputMode: 'numeric' })}{field('price', 'Price', { inputMode: 'decimal', placeholder: '0.00' })}</div>
        <label>Note<textarea rows={3} value={v.note} onChange={(e) => setV({ ...v, note: e.target.value })} /></label>
        <label className="check"><input type="checkbox" checked={v.isRush} onChange={(e) => setV({ ...v, isRush: e.target.checked })} />Rush order, 10% more</label>
        <output>Total {money(total)}</output>
        <button className="main" disabled={save.isPending}>Save order</button>
      </form>
    </>
  )
}
