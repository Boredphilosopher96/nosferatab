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

  const values = wasm.blood_alloc(36, 16) >>> 0
  const small = () => innerWidth <= 760
  function paint(scene, s, v) {
    new Float32Array(wasm.memory.buffer, values, 9).set(v)
    const n = s.w * s.h
    wasm.paint_picture(scene, s.w, s.h, values, 9, s.ptr + n * 4, n * 2, s.ptr, n)
    s.show()
  }

  function wall(box, end) {
    const cell = () => (small() ? 2 : 3), s = screen(box, cell), host = box.parentElement
    let time = 2, shown = still ? 1 : 0, x = 0, y = 0, vx = 0, vy = 0, goal = null, home, foot, size, top
    const picture = {
      resize() {
        s.fit(box.clientWidth, box.clientHeight, 3)
        s.canvas.style.cssText = `width:${s.w * cell()}px;height:${s.h * cell()}px`
        const o = host.getBoundingClientRect(), c = cell(), w = o.width
        if (end) {
          const word = $('.name', host).getBoundingClientRect()
          size = Math.min((word.top - o.top) * 0.88, w * 0.8)
          foot = [w * 0.62, word.top - o.top + word.height * 0.12]
          home = [foot[0] - size * 0.52, foot[1] - size * 0.78]
          top = () => 1e9
        } else {
          const steps = [...host.querySelectorAll('h1 span')].map((e) => e.getBoundingClientRect())
          const ground = $('.ground', host).getBoundingClientRect().top - o.top, first = steps[0].top - o.top
          size = small() ? Math.min(first * 0.86, w * 0.92) : Math.min(ground * 0.80, w * 0.46)
          foot = small() ? [w * 0.72, steps[1].top - o.top + size * 0.10] : [w * 0.80, ground + size * 0.04]
          home = small() ? [w * 0.23, first - size * 0.36] : [steps[0].width * 0.86, first - size * 0.23]
          top = (at) => steps.reduce((y, r) => (at < r.width + size * 0.1 ? Math.min(y, r.top - o.top) : y), ground) - size * 0.13
        }
        size /= c
        if (!x) [x, y] = home
      },
      frame(dt) {
        time += dt
        shown = Math.min(1, shown + dt / 1.6)
        const [gx, gy] = goal ?? [home[0] + Math.sin(time * 0.8) * 26 * !end, home[1] + Math.sin(time * 1.3) * 12 * !end]
        const steps = 4
        for (let i = 0; i < steps && dt; i++) {
          vx += ((gx - x) * 60 - vx * 11) * dt / steps
          vy += ((Math.min(gy, top(x)) - y) * 60 - vy * 11) * dt / steps
          x += vx * dt / steps
          y += vy * dt / steps
        }
        const c = cell(), tilt = Math.max(-0.7, Math.min(0.7, vx * 0.0006)) + Math.sin(time * 1.1) * 0.05
        paint(0, s, [time, x / c, y / c, tilt, foot[0] / c, foot[1] / c, size, 1 - (1 - shown) ** 3, end ? 1 : 0])
      },
    }
    if (!end && !still) {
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

  function dawn(box) {
    const cell = () => (small() ? 2 : 3), s = screen(box, cell)
    let time = 0
    watch(box, {
      resize() {
        s.fit(box.clientWidth, box.clientHeight, 3)
        s.canvas.style.cssText = `width:${s.w * cell()}px;height:${s.h * cell()}px`
      },
      frame(dt) {
        time += dt
        const { w, h } = s
        if (!small()) {
          const size = Math.min(h * 0.82, w * 0.36)
          return paint(1, s, [time, w * 0.565, h * 1.02 - size * 0.61, 0, w * 0.50, h * 1.02, size, 1, 0])
        }
        const o = box.getBoundingClientRect(), gap = ($('.no', box.parentElement).getBoundingClientRect().top - o.top) / cell()
        paint(2, s, [time, w * 0.62, gap - 105, 0, w * 0.55, gap - 14, 165, 1, 0])
      },
    })
  }

  function tube(box) {
    const which = +box.dataset.tube, cell = () => 2, s = screen(box, cell)
    let time = 0, shown = still ? 1 : 0, slosh = 0, v = 0, y = scrollY
    watch(box, {
      resize() { s.fit(s.canvas.clientWidth, s.canvas.clientHeight, 1) },
      frame(dt) {
        time += dt
        shown = Math.min(1, shown + dt / (1.6 + which * 0.25))
        // Scrolling and the pointer shake the glass.
        v += (scrollY - y) * 0.012 * (which % 2 ? -1 : 1) - slosh * 70 * dt - v * 1.6 * dt
        y = scrollY
        slosh = Math.max(-1, Math.min(1, slosh + v * dt))
        wasm.paint_tube(which, s.w, s.h, 64 / cell(), time, shown, slosh, s.ptr, s.w * s.h)
        s.show()
      },
    })
    if (!still) box.addEventListener('pointermove', (e) => { v += Math.max(-1, Math.min(1, e.movementX * 0.08)) })
  }

  for (const box of document.querySelectorAll('[data-picture]')) box.dataset.picture === 'dawn' ? dawn(box) : wall(box, box.dataset.picture === 'end')
  for (const box of document.querySelectorAll('[data-tube]')) tube(box)
}
