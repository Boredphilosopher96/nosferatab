// Vite's side of a change: when it has noticed one.

// With an even number the mean of the two in the middle.
export const median = (list) => {
  const l = list.toSorted((a, b) => a - b), half = l.length >> 1
  return l.length % 2 ? l[half] : (l[half - 1] + l[half]) / 2
}

// Hears what Vite tells the pages. `next` gives the time of the first message after the call.
export async function listen(url) {
  const client = await (await fetch(`${url}/@vite/client`)).text()
  const token = /wsToken = "([^"]+)"/.exec(client)?.[1]
  if (!token) throw new Error("Vite's client has no token for its web socket")
  const line = new WebSocket(`${url.replace('http', 'ws')}/?token=${token}`, 'vite-hmr')
  let hear = () => {}
  line.addEventListener('message', (m) => {
    const now = performance.now()
    if (['update', 'full-reload'].includes(JSON.parse(m.data).type)) hear(now)
  })
  await new Promise((r, no) => { line.addEventListener('open', r); line.addEventListener('error', () => no(new Error('no connection to Vite'))) })
  return {
    next: () => new Promise((r, no) => {
      const late = setTimeout(() => no(new Error('Vite told of no change in 5 s')), 5000)
      hear = (at) => { clearTimeout(late); r(at) }
    }),
    close: () => line.close(),
  }
}
