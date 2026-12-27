export async function api(path, body) {
  const r = await fetch(`/api/${path}`, body === undefined ? {} : {
    method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
  })
  if (!r.ok) throw Object.assign(new Error((await r.json().catch(() => ({}))).message ?? `${r.status}`), { status: r.status })
  return r.json()
}
export const money = (cents) => (cents / 100).toLocaleString('en-US', { style: 'currency', currency: 'USD' })
