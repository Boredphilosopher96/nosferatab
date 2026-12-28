// Runs the pictures that ../src/night.blood paints: when they are seen, 24 times a second like film, and once if motion is reduced.
const FILM = 1000 / 24
const $ = (selector, from = document) => from.querySelector(selector)

export async function pictures(module, still) {
  const { exports: wasm } = await WebAssembly.instantiate(module, {})
  wasm.__wasm_call_ctors?.()
  const running = new Set()
  let last = 0
  const loop = (now) => {
    if (!running.size) { last = 0; return }
    requestAnimationFrame(loop)
    if (now - last < FILM - 4) return
    const dt = last ? Math.min(0.1, (now - last) / 1000) : FILM / 1000
    last = now
    for (const p of running) p.frame(dt)
  }

  // A canvas in cells, with the memory that Blood paints into.
  function screen(box, cell) {
    const canvas = document.createElement('canvas')
    box.prepend(canvas)
    const ink = canvas.getContext('2d')
    let ptr = 0, size = 0, w = 0, h = 0
    const s = {
      canvas, get w() { return w }, get h() { return h },
      fit(width, height, layers) {
        const [nw, nh] = [Math.max(8, Math.ceil(width / cell())), Math.max(8, Math.ceil(height / cell()))]
        if (nw === w && nh === h) return
        ;[w, h] = [nw, nh]
        ;[canvas.width, canvas.height] = [w, h]
        if (ptr) wasm.blood_free(ptr, size)
        size = w * h * 4 * layers
        ptr = wasm.blood_alloc(size, 16) >>> 0
      },
      get ptr() { return ptr },
      show() { ink.putImageData(new ImageData(new Uint8ClampedArray(wasm.memory.buffer, ptr, w * h * 4), w, h), 0, 0) },
    }
    return s
  }

  function watch(box, picture) {
    new ResizeObserver(() => { picture.resize(); if (still || !running.has(picture)) picture.frame(0) }).observe(box)
    if (still) return
    new IntersectionObserver(([e]) => {
      if (!e.isIntersecting) { running.delete(picture); return }
      const idle = !running.size
      running.add(picture)
      if (idle) requestAnimationFrame(loop)
    }).observe(box)
  }

  const values = wasm.blood_alloc(512, 16) >>> 0
  const small = () => innerWidth <= 760
  const cell = () => (small() ? 2 : 3)
  function paint(scene, s, v) {
    new Float32Array(wasm.memory.buffer, values, v.length).set(v)
    const n = s.w * s.h
    wasm.paint_picture(scene, s.w, s.h, values, v.length, s.ptr + n * 4, n * 2, s.ptr, n)
    s.show()
  }
  function fit(s, box) {
    s.fit(box.clientWidth, box.clientHeight, 3)
    s.canvas.style.cssText = `width:${s.w * cell()}px;height:${s.h * cell()}px`
  }
  // Where an element stands in the picture, in cells: left, top, right, bottom.
  function place(e, box) {
    const r = e.getBoundingClientRect(), o = box.getBoundingClientRect(), c = cell()
    return [(r.left - o.left) / c, (r.top - o.top) / c, (r.right - o.left) / c, (r.bottom - o.top) / c]
  }
  const ease = (t) => 1 - (1 - Math.min(1, Math.max(0, t))) ** 3

  function wall(box) {
    const s = screen(box, cell), host = box.parentElement
    let time = 2, shown = still ? 1 : 0, x = 0, y = 0, vx = 0, vy = 0, goal = null, home, foot, size, top
    const picture = {
      resize() {
        fit(s, box)
        const o = host.getBoundingClientRect(), w = o.width
        const steps = [...host.querySelectorAll('.step')].map((e) => e.getBoundingClientRect())
        const ground = $('.ground', host).getBoundingClientRect().top - o.top, first = steps[0].top - o.top
        size = small() ? Math.min(first * 0.98, w * 0.92) : Math.min(ground * 0.86, w * 0.46, first * 3.8)
        foot = small() ? [w * 0.72, steps[2].top - o.top + size * 0.10] : [w * 0.78, ground + size * 0.04]
        home = small() ? [w * 0.23, first - size * 0.36] : [steps[0].width * 0.95, first - size * 0.145]
        top = (at) => steps.reduce((y, r) => (at < r.width + size * 0.1 ? Math.min(y, r.top - o.top) : y), ground) - size * 0.13
        size /= cell()
        if (!x) [x, y] = home
      },
      frame(dt) {
        time += dt
        shown = Math.min(1, shown + dt / 1.6)
        const [gx, gy] = goal ?? [home[0] + Math.sin(time * 0.8) * 26, home[1] + Math.sin(time * 1.3) * 12]
        const steps = 4
        for (let i = 0; i < steps && dt; i++) {
          vx += ((gx - x) * 60 - vx * 11) * dt / steps
          vy += ((Math.min(gy, top(x)) - y) * 60 - vy * 11) * dt / steps
          x += vx * dt / steps
          y += vy * dt / steps
        }
        const c = cell(), tilt = Math.max(-0.7, Math.min(0.7, vx * 0.0006)) + Math.sin(time * 1.1) * 0.05
        paint(0, s, [time, x / c, y / c, tilt, foot[0] / c, foot[1] / c, size, ease(shown)])
      },
    }
    if (!still) {
      let rest = 0
      const to = (e) => {
        const o = host.getBoundingClientRect()
        goal = [e.clientX - o.left, e.clientY - o.top]
        clearTimeout(rest)
        if (e.pointerType !== 'mouse') rest = setTimeout(() => { goal = null }, 1800)
      }
      host.addEventListener('pointermove', to)
      host.addEventListener('pointerdown', to)
      host.addEventListener('pointerleave', () => { goal = null })
    }
    watch(box, picture)
  }

  // The page of `trace`: left, top, width, height, what it shows (0 a bar, 1 a chart, 2 a card), and the line that styles it.
  const BLOCKS = [
    [0.07, 0.08, 0.24, 0.07, 0, 1], [0.74, 0.07, 0.19, 0.09, 0, 5], [0.07, 0.23, 0.86, 0.30, 1, 2],
    [0.07, 0.61, 0.26, 0.17, 2, 6], [0.37, 0.61, 0.26, 0.17, 2, 6], [0.67, 0.61, 0.26, 0.17, 2, 6],
    [0.07, 0.86, 0.36, 0.05, 0, 9], [0.71, 0.84, 0.22, 0.09, 0, 10],
  ]
  // Something breaks, one finger finds it, and the other finds its line. Every few seconds, or where the visitor pokes the page.
  function trace(box) {
    const s = screen(box, cell), host = box.parentElement
    const order = [1, 4, 7, 2]
    let time = 0, turn = 0, which = order[0], since = still ? 9 : 0, page, code, body, floor, size, stacked
    const aim = () => {
      const [u, v, w, h, , line] = BLOCKS[which]
      const [pw, ph] = [page[2] - page[0], page[3] - page[1]]
      const at = stacked ? 0.3 : 0.72
      return [
        [page[0] + (u + w * at) * pw, page[1] + (v + h * 0.75) * ph],
        [code[0] + (code[2] - code[0]) * 0.52, code[1] + (0.06 + 0.88 * (line + 0.55) / 12) * (code[3] - code[1])],
      ]
    }
    let left, right
    watch(box, {
      resize() {
        fit(s, box)
        floor = place($('h2', host), box)[1]
        const w = s.w, side = 72 / cell()
        // Where there is more height than width, the code stands under the page.
        stacked = w < floor * 1.15
        if (stacked) {
          const pw = Math.min(w * 0.88, floor * 0.68), left = (w - pw) / 2 - w * 0.03
          size = floor * 0.50
          body = left + pw * 0.86
          page = [left, 14, left + pw, 14 + pw * 0.62]
          code = [left, floor - 14 - pw * 0.66, left + pw * 0.90, floor - 14]
        } else {
          size = Math.min(floor * 0.86, w * 0.42)
          body = w / 2
          const pw = Math.min(w * 0.36, floor * 0.92), ph = pw * 0.70, y = (floor - ph) * 0.42
          const gap = Math.max(side * 0.7, (w - floor * 2.45) / 2)
          page = [gap, y, gap + pw, y + ph]
          code = [w - gap - pw, y, w - gap, y + ph]
        }
        ;[left, right] = aim()
      },
      frame(dt) {
        time += dt
        since += dt
        if (since > 5.2 && !still) { since = 0; which = order[++turn % order.length] }
        const [l, r] = aim(), k = still ? 1 : 1 - Math.exp(-dt * 7)
        // The right hand moves once the left one has found it.
        left = left.map((a, i) => a + (l[i] - a) * (since > 0.35 ? k : 0))
        right = right.map((a, i) => a + (r[i] - a) * (since > 0.9 ? k : 0))
        const fall = Math.min(1, since / 0.3), slip = since > 9 || still ? 1 : fall < 1 ? fall * fall : 1 - Math.exp(-(since - 0.3) * 6) * Math.abs(Math.sin((since - 0.3) * 12)) * 0.35
        paint(1, s, [time, ...page, ...code, body, floor + size * 0.02, size, ...left, ...right, which, slip, Math.max(0, Math.min(1, (since - 1) / 0.9)), BLOCKS[which][5], ...BLOCKS.flatMap((b) => b.slice(0, 5))])
      },
    })
    if (still) return
    host.addEventListener('pointerdown', (e) => {
      const o = box.getBoundingClientRect(), pw = page[2] - page[0], ph = page[3] - page[1]
      const u = ((e.clientX - o.left) / cell() - page[0]) / pw, v = ((e.clientY - o.top) / cell() - page[1]) / ph
      const hit = BLOCKS.findIndex(([x, y, w, h]) => u > x - 0.02 && u < x + w + 0.02 && v > y - 0.03 && v < y + h + 0.03)
      if (hit >= 0 && hit !== which) { which = hit; since = 0 }
    })
  }

  // The eyes look where the visitor does.
  function face(box) {
    const s = screen(box, cell), host = box.parentElement
    let time = 0, x = 0, y = 0, goal = null, bar, scale, off, ey
    watch(box, {
      resize() {
        fit(s, box)
        bar = place($('h2', host), box)
        const space = bar[1]
        scale = Math.min(s.w * 0.43 / 92, space * 0.74 / 84)
        off = Math.min(s.w * 0.25, scale * 62)
        ey = space * 0.56
      },
      frame(dt) {
        time += dt
        const [gx, gy] = goal ?? [Math.sin(time * 0.9), Math.sin(time * 1.7) * 0.5]
        const k = 1 - Math.exp(-dt * 9)
        x += (gx - x) * k
        y += (gy - y) * k
        const beat = time % 4.6, open = !still && beat < 0.24 ? Math.max(0.06, Math.abs(beat - 0.12) / 0.12) : 1
        const fang = Math.min(s.h - bar[3] - 8, (bar[2] - bar[0]) * 0.17)
        paint(2, s, [time, x, y, off, ey, scale, ...bar, fang, open, scale * 3.4, ey - scale * 56])
      },
    })
    if (still) return
    addEventListener('pointermove', (e) => {
      if (e.pointerType !== 'mouse') return
      const o = box.getBoundingClientRect()
      goal = [(e.clientX - o.left) / o.width * 2 - 1, Math.max(-1, Math.min(1, (e.clientY - o.top) / o.height * 2.4 - 1))]
    })
    document.addEventListener('pointerleave', () => { goal = null })
  }

  // The CI suite of docs/performance.md at its real pace: 3.18 s against 6.37 s.
  const OURS = 3.18, THEIRS = 6.37
  function race(box) {
    const s = screen(box, cell), host = box.parentElement
    let time = 0, run = still ? OURS : -0.5, stairs
    watch(box, {
      resize() {
        fit(s, box)
        const words = place($('h2', host), box), steps = 12, land = small() ? 24 : Math.min(52, s.w * 0.1)
        const wide = Math.min((s.w / 2 - land - 4) / steps, s.h * 0.075)
        const size = small() ? 56 : s.h * 0.27
        const top = size * 1.5
        stairs = [s.w / 2, top, land, wide, (small() ? words[1] - top - 6 : Math.min((words[1] - top) * 1.30, s.h - 26 - top)) / steps, steps, size]
      },
      frame(dt) {
        time += dt
        run += dt
        if (run > THEIRS + 2.6) run = -0.5
        const at = Math.max(0, run)
        paint(3, s, [time, ...stairs, Math.min(1, at / THEIRS), Math.min(1, at / OURS)])
      },
    })
  }

  function coffin(box) {
    const s = screen(box, cell), host = box.parentElement
    let time = 0, up = still ? 1 : 0, at, size
    watch(box, {
      resize() {
        fit(s, box)
        at = place($('.coffin', host), box)
        size = small() ? 150 : Math.min(at[1] * 1.9, 210)
      },
      frame(dt) {
        time += dt
        up = Math.min(1, up + dt / 1.4)
        const stands = small() ? 1 : 0, x = stands ? s.w / 2 : at[0] + (at[2] - at[0]) * 0.64
        const rim = stands ? at[1] : at[1] + (at[3] - at[1]) * 0.11 * (0.64 - 0.24) / 0.76
        paint(4, s, [time, ...at, stands, x, rim - size * (0.055 * ease(up) - 0.12 * (1 - ease(up)) + Math.sin(time * 1.3) * 0.006), size, rim])
      },
    })
  }

  const paints = { wall, trace, face, race, coffin }
  for (const box of document.querySelectorAll('[data-picture]')) paints[box.dataset.picture](box)
}
