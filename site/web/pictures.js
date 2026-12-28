// Runs the pictures that ../src/night.blood paints: when they are seen, 24 times a second like film, and once if motion is reduced.
const FILM = 1000 / 24
// The scroll flight's length in screens, as in site.css: 720svh less the one that is seen.
const FILM_LONG = 6.2
const $ = (selector, from = document) => from.querySelector(selector)

export async function pictures(module, still) {
  const { exports: wasm } = await WebAssembly.instantiate(module, {})
  wasm.__wasm_call_ctors?.()
  const running = new Set()
  let last = 0, scrolled = -1
  const loop = (now) => {
    if (!running.size) { last = 0; return }
    requestAnimationFrame(loop)
    // Film runs at 24 pictures a second, but scrolling has to feel direct.
    const moves = scrollY !== scrolled || flight.moves
    if (now - last < (moves ? 12 : FILM - 4)) return
    const dt = last ? Math.min(0.1, (now - last) / 1000) : FILM / 1000
    last = now
    scrolled = scrollY
    flight.read(dt)
    for (const p of running) p.frame(dt)
  }

  // Scrolling flies the camera: into the head, through its eyes into what is red there, and out of that again. What broke bleeds until
  // the picture is full, and the blood runs off over the race. `at` counts screens.
  const film = $('.film')
  const flight = {
    on: false, at: 0, moves: false,
    read(dt) {
      const to = this.on ? Math.max(0, Math.min(1, -film.getBoundingClientRect().top / (film.offsetHeight - innerHeight))) * FILM_LONG : 0
      this.at += (to - this.at) * (dt ? 1 - Math.exp(-dt * 14) : 1)
      if (Math.abs(to - this.at) < 0.0008) this.at = to
      this.moves = this.at !== to
    },
    // A short window has no room for it.
    fit() {
      this.on = !still && innerHeight >= 560
      document.documentElement.classList.toggle('flight', this.on)
    },
  }
  const DIVE = [0.04, 1.05], INTO = [1.5, 2.2], OUT = [2.2, 2.95], FLOOD = [3.3, 3.85], DRAIN = [3.85, 4.25], POUR = [5.35, 5.95]
  const part = ([from, to]) => Math.max(0, Math.min(1, (flight.at - from) / (to - from)))
  flight.fit()
  flight.read(0)
  // The comparison's own ground takes over where the race's last picture ends.
  const mirror = $('.mirror')
  const poured = () => mirror.classList.toggle('poured', !flight.on || flight.at >= POUR[1] || film.getBoundingClientRect().bottom < innerHeight * 0.9)
  addEventListener('scroll', poured, { passive: true })
  // Where the ground changes from Chromium's to ours, from 0 to 1 of the comparison.
  const split = () => { const f = place($('figure', mirror), mirror); return mix(f[0], f[2], parseFloat(getComputedStyle(mirror).getPropertyValue('--at')) / 100) }
  addEventListener('resize', () => { flight.fit(); poured() })
  // The keyboard may reach a button that the camera isn't at.
  function back(host, at) {
    host.addEventListener('focusin', () => {
      if (flight.on && Math.abs(flight.at - at) > 0.4) scrollTo({ top: film.offsetTop + at / FILM_LONG * (film.offsetHeight - innerHeight), behavior: 'instant' })
    })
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
    wasm.paint_picture(scene, s.w, s.h, values, v.length, s.ptr + n * 4, n * 3, s.ptr, n)
    s.show()
  }
  function fit(s, box) {
    s.fit(box.clientWidth, box.clientHeight, 4)
    s.canvas.style.cssText = `width:${s.w * cell()}px;height:${s.h * cell()}px`
  }
  // Where an element stands in the picture, in cells: left, top, right, bottom. The camera doesn't change it.
  function place(e, host, c = cell()) {
    let x = 0, y = 0
    for (let o = e; o && o !== host; o = o.offsetParent) { x += o.offsetLeft; y += o.offsetTop }
    return [x / c, y / c, (x + e.offsetWidth) / c, (y + e.offsetHeight) / c]
  }
  const ease = (t) => 1 - (1 - Math.min(1, Math.max(0, t))) ** 3
  const smooth = (from, to, v) => { const t = Math.max(0, Math.min(1, (v - from) / (to - from))); return t * t * (3 - 2 * t) }
  const mix = (a, b, t) => a + (b - a) * t
  // A camera that magnifies `z` times and shows what is at `from` at `to`, for the picture and for the words on it.
  function camera(from, to, z) {
    return {
      z, x: (v) => to[0] + (v - from[0]) * z, y: (v) => to[1] + (v - from[1]) * z,
      words(e, seen) {
        const c = cell()
        const [ox, oy] = [e.offsetLeft / c, e.offsetTop / c]
        e.style.transform = z === 1 ? '' : `translate(${(to[0] + (ox - from[0]) * z - ox) * c}px,${(to[1] + (oy - from[1]) * z - oy) * c}px) scale(${z})`
        dissolve(e, seen)
      },
    }
  }
  // Words come and go in big pixels too: 0 is gone, 1 is there.
  const HOLES = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5], tiles = []
  function dissolve(e, seen) {
    const n = Math.round(seen * 8)
    if (e.seen === n) return
    e.seen = n
    // Hidden words would lose the keyboard that has just arrived there.
    e.style.visibility = n || e.contains(document.activeElement) ? '' : 'hidden'
    if (n && n < 8 && !tiles[n]) {
      const tile = Object.assign(document.createElement('canvas'), { width: 48, height: 48 }), ink = tile.getContext('2d')
      HOLES.forEach((h, i) => { if (h < n * 2) ink.fillRect(i % 4 * 12, (i >> 2) * 12, 12, 12) })
      tiles[n] = `url(${tile.toDataURL()})`
    }
    const mask = n && n < 8 ? `${tiles[n]} 0 0 / ${cell() * 4}px` : ''
    e.style.webkitMask = mask
    e.style.mask = mask
  }
  const HEAD = 0.00066
  const look = {}
  const limit = (v, by) => Math.max(-by, Math.min(by, v))

  // The vampire wants its head. The head follows the pointer, and can be taken and thrown: down the headline's steps, or onto the neck.
  function wall(box) {
    const s = screen(box, cell), host = box.parentElement, words = $('.words', host), titles = [...host.querySelectorAll('.step')]
    let time = 2, shown = still ? 1 : 0, goal = null, home, foot, size, wide, corners, ground, reach
    // What the head does: 0 follows, 1 is held, 2 flies, 3 is on.
    let does = still ? 0 : 2, since = 0, x = 0, y = 0, vx = 150, vy = 0, turn = 0, spin = 3, flash = 0, lunge = 0, hand = null, wait = 0.7
    const step = (at) => corners.findIndex(([right]) => at < right + size * 0.1)
    const floor = (at) => { const i = step(at); return (i < 0 ? ground : corners[i][1]) - size * 0.13 }
    const land = (speed) => {
      const i = step(x)
      if (i >= 0 && speed > 160) titles[i].animate([{ transform: `translateY(${Math.min(small() ? 9 : 22, speed * 0.014)}px)` }, { transform: 'none' }], { duration: 420, easing: 'cubic-bezier(.2, 2.2, .4, 1)' })
    }
    const neck = () => [foot[0] - size * 0.06, foot[1] - size * 0.99]
    const loose = (dt) => {
      vy += 2600 * dt
      const to = x + vx * dt
      if (to < size * 0.14 || to > wide - size * 0.14 || (floor(to) < y - 4 && vx < 0)) { vx *= -0.6; land(0) } else x = to
      y += vy * dt
      if (y > floor(x)) {
        y = floor(x)
        land(vy)
        vy *= -0.62
        vx *= 0.86
        spin = vx / (size * 0.13)
      }
      turn += spin * dt
      if (since > (goal ? 1.5 : 2.3)) { does = 0; since = 0 }
    }
    const picture = {
      resize() {
        fit(s, box)
        const w = wide = host.clientWidth
        corners = titles.map((e) => place(e, host, 1).slice(1, 3).reverse())
        const first = corners[0][1]
        ground = place($('.ground', host), host, 1)[1]
        size = small() ? Math.min(first * 0.98, w * 0.92) : Math.min(ground * 0.86, w * 0.46, first * 3.8)
        foot = small() ? [w * 0.72, corners[2][1] + size * 0.10] : [w * 0.78, ground + size * 0.04]
        home = small() ? [w * 0.23, first - size * 0.36] : [corners[0][0] * 0.95, first - size * 0.145]
        reach = size * 0.17
        if (!hand) { [x, y] = still ? home : [size * 0.15, -size * 0.2]; hand = [...home] }
      },
      frame(dt) {
        time += dt
        since += dt
        shown = Math.min(1, shown + dt / 1.6)
        const t = part(DIVE), off = flight.on && t >= 1
        host.classList.toggle('off', off)
        if (off) return
        if (t && does) { does = 0; turn = 0 }
        const [gx, gy] = goal && !t ? goal : [home[0] + Math.sin(time * 0.8) * 26, home[1] + Math.sin(time * 1.3) * 12]
        // Left alone for a while, it goes home by itself, in an arc that ends on the neck.
        if (goal || t || does) wait = Math.max(wait, goal ? 6 : 0.7)
        else if ((wait -= dt) < 0) {
          const [nx, ny] = neck(), T = 0.85
          does = 2
          since = 0
          wait = 11
          vx = (nx - x) / T
          vy = (ny - y) / T - 1300 * T
          spin = 7.4
        }
        const steps = 4, d = dt / steps
        for (let i = 0; i < steps && dt; i++) {
          if (does === 0) {
            vx += ((gx - x) * 60 - vx * 11) * d
            vy += ((Math.min(gy, floor(x)) - y) * 60 - vy * 11) * d
            x += vx * d
            y += vy * d
            turn += (limit(vx * 0.0006, 0.7) + Math.sin(time * 1.1) * 0.05 - turn) * Math.min(1, d * 12)
          } else if (does === 1) {
            const k = 1 - Math.exp(-d * 40), [dx, dy] = [(gx - x) * k, (gy - y) * k]
            x += dx
            y += dy
            vx += (dx / d - vx) * Math.min(1, d * 22)
            vy += (dy / d - vy) * Math.min(1, d * 22)
            turn += (limit(vx * 0.0005, 0.9) - turn) * Math.min(1, d * 14)
          } else if (does === 2) loose(d)
        }
        const on = neck()
        if ((does === 1 || (does === 2 && since < 2 && since > 0.3 && shown === 1)) && Math.hypot(x - on[0], y - on[1]) < reach) { does = 3; since = 0; flash = 1 }
        if (does === 3) {
          ;[x, y] = on
          turn = since > 2.1 ? Math.sin(time * 60) * 0.12 : Math.sin(time * 5) * 0.05
          vx = vy = 0
          // It never lasts.
          if (since > 2.7) { does = 2; since = 0; vx = small() ? -260 : -620; vy = -1250; spin = -9 }
        }
        flash = since < 0.1 && does === 3 ? 1 : flash * Math.exp(-dt * 4)
        lunge += ((does === 2 ? limit((x - foot[0]) * 0.3, size * 0.5) : 0) - lunge) * (1 - Math.exp(-dt * 5))
        const want = does === 3 ? [foot[0] - size * 0.60, foot[1] - size * (1.22 + Math.sin(time * 9) * 0.05)] : [x, y]
        hand = hand.map((v, i) => v + (want[i] - v) * (dt && does !== 1 ? 1 - Math.exp(-dt * 16) : 1))
        const c = cell(), at = [x / c, y / c], tall = size / c, fly = Math.min(0.045, size * 0.9 / Math.hypot(vx, vy, 1)) * (t ? 0 : 1)
        const near = t * t * (3 - 2 * t), full = look.scale, unit = tall * HEAD * (full / (tall * HEAD)) ** near
        const to = t ? [mix(at[0], s.w / 2, near), mix(at[1], look.ey - 15 * full, near)] : at, cam = camera(at, to, t ? unit / (tall * HEAD) : 1)
        const jaw = does === 1 ? 0.7 + 0.5 * Math.sin(time * 15) : does === 3 ? 1.1 : 1
        const all = [
          time, ...to, t ? 0 : turn, cam.x((foot[0] + lunge) / c), cam.y(foot[1] / c), tall * cam.z, ease(shown), cam.x(0), cam.y(0),
          cam.x(hand[0] / c), cam.y(hand[1] / c), to[0] - vx * fly / c, to[1] - vy * fly / c, jaw, flash, does === 3 ? 0 : 0.85,
          ...corners.flatMap(([a, b]) => [cam.x(a / c), cam.y(b / c)]),
        ]
        cam.words(words, t ? 1 - smooth(0.6, 0.7, t) : 1)
        if (!t) return paint(0, s, all)
        // Into the head, whose face becomes the next scene.
        const b = smooth(0.5, 1, t), bar = [-90, 74, 90, 96].map((v, i) => mix(to[i % 2] + v * unit, look.bar[i], b))
        paint(2, s, [
          time, 0, 0, to[0], mix(61 * unit, look.off, b), to[1] + 15 * unit, unit, ...bar, mix(56 * unit, look.fang, b), 1, look.dot * b, mix(to[1] - 98 * unit, look.doty, b),
          to[1], unit * (1 + (small() ? b * 14 : b * b * 4)), smooth(0.25, 0.8, t), ...all,
        ])
      },
    }
    if (!still) {
      let rest = 0
      const to = (e) => {
        const o = host.getBoundingClientRect()
        goal = [e.clientX - o.left, e.clientY - o.top]
        clearTimeout(rest)
        if (e.pointerType !== 'mouse' && does !== 1) rest = setTimeout(() => { goal = null }, 1800)
      }
      const near = (e) => { const o = host.getBoundingClientRect(); return Math.hypot(e.clientX - o.left - x, e.clientY - o.top - y) < size * 0.28 }
      const drop = (e) => {
        if (does !== 1) return
        does = 2
        since = 0
        ;[vx, vy] = [limit(vx, 3200), limit(vy, 3200)]
        spin = vx * 0.006
        host.style.cursor = ''
        if (e.pointerType !== 'mouse') goal = null
      }
      host.addEventListener('pointermove', to)
      host.addEventListener('pointerdown', (e) => {
        to(e)
        if (e.button || e.target.closest('a') || (e.pointerType !== 'mouse' && !near(e))) return
        host.setPointerCapture(e.pointerId)
        does = 1
        host.style.cursor = 'grabbing'
      })
      // A finger on the head takes it. Everywhere else it scrolls.
      host.addEventListener('touchstart', (e) => { if (e.touches.length === 1 && near(e.touches[0])) e.preventDefault() }, { passive: false })
      host.addEventListener('pointerup', drop)
      host.addEventListener('pointercancel', drop)
      host.addEventListener('pointerleave', () => { if (does !== 1) goal = null })
    }
    back(host, 0)
    watch(box, picture)
  }

  // The page of `trace`: left, top, width, height, what it shows (0 a bar, 1 a chart, 2 a card), and the line that styles it.
  const BLOCKS = [
    [0.07, 0.08, 0.24, 0.07, 0, 1], [0.74, 0.07, 0.19, 0.09, 0, 5], [0.07, 0.23, 0.86, 0.30, 1, 2],
    [0.07, 0.61, 0.26, 0.17, 2, 6], [0.37, 0.61, 0.26, 0.17, 2, 6], [0.67, 0.61, 0.26, 0.17, 2, 6],
    [0.07, 0.86, 0.36, 0.05, 0, 9], [0.71, 0.84, 0.22, 0.09, 0, 10],
  ]
  // What may be on that line, for each block.
  const CSS = ['font-size: 4rem;', 'margin-right: -14px;', 'width: 1200px;', 'float: left;', 'height: 120px;', 'float: right;', 'margin-top: 9px;', 'position: absolute;']
  const NONE = BLOCKS.length
  // Something breaks, one finger finds it, and the other finds its line. Every few seconds, or where the visitor pokes or drags the page.
  // A click on the line mends it.
  function trace(box) {
    const s = screen(box, cell), host = box.parentElement, words = $('h2', host)
    const line = host.appendChild(Object.assign(document.createElement('code'), { className: 'blame', ariaHidden: 'true' }))
    const order = [1, 4, 7, 2], moved = BLOCKS.map(() => [0, 0])
    let time = 0, turn = 0, which = order[0], since = still ? 9 : 0, page, code, body, floor, size, stacked, left, right, held = null, over = NONE
    const spot = (i) => [BLOCKS[i][0] + moved[i][0], BLOCKS[i][1] + moved[i][1], ...BLOCKS[i].slice(2)]
    const row = (i) => code[1] + (0.06 + 0.88 * i / 12) * (code[3] - code[1])
    const aim = () => {
      // Mended, so both hands are free.
      if (which === NONE) return [[body - size * 0.36, floor - size * 1.02], [body + size * 0.36, floor - size * 1.02]]
      const [u, v, w, h, , at] = spot(which)
      return [
        [page[0] + (u + w * (stacked ? 0.3 : 0.72)) * (page[2] - page[0]), page[1] + (v + h * 0.75) * (page[3] - page[1])],
        [code[0] + (code[2] - code[0]) * (stacked ? 0.72 : 0.30), row(at + 0.55)],
      ]
    }
    const crack = (i) => { which = i; since = 0 }
    watch(box, {
      resize() {
        fit(s, box)
        floor = place(words, host)[1]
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
        line.style.fontSize = `${(code[3] - code[1]) * cell() * 0.054}px`
        line.style.height = `${(code[3] - code[1]) * cell() * 0.88 / 12}px`
      },
      frame(dt) {
        const t = flight.on ? part(OUT) : 1, full = part(FLOOD), off = flight.on && (!t || full >= 1)
        host.classList.toggle('off', off)
        if (off) return
        time += dt
        since += dt
        // The shot begins inside the block that broke, so nothing else may break until all is in view.
        if (t < 0.7) { which = order[turn = 0]; since = 0.32; moved[which] = [0, 0] }
        if (held) since = Math.min(since, 0.36)
        if (full) since = Math.max(1.9, Math.min(since, 5))
        if (which === NONE ? since > 1.7 : since > 5.2 && !still) crack(order[++turn % order.length])
        moved.forEach((m, i) => { if (i !== which) moved[i] = m.map((v) => v * Math.exp(-dt * 9)) })
        const [l, r] = aim(), k = still ? 1 : 1 - Math.exp(-dt * (held ? 18 : 7))
        // The right hand moves once the left one has found it.
        left = left.map((a, i) => a + (l[i] - a) * (since > 0.35 || which === NONE ? k : 0))
        right = right.map((a, i) => a + (r[i] - a) * (since > 0.9 || which === NONE ? k : 0))
        const fall = Math.min(1, since / 0.3)
        const slip = held ? 0.5 + Math.sin(time * 7) * 0.2 : since > 9 || still ? 1 : fall < 1 ? fall * fall : 1 - Math.exp(-(since - 0.3) * 6) * Math.abs(Math.sin((since - 0.3) * 12)) * 0.35
        const near = 1 - smooth(0, 1, t), [u, v, w, h] = BLOCKS[order[0]], [bw, bh] = [w * (page[2] - page[0]), h * (page[3] - page[1])]
        const lean = 0.42 - 0.26 * w, [cs, sn] = [Math.cos(lean), Math.sin(lean)]
        const from = [page[0] + u * (page[2] - page[0]) + (bw * cs - bh * sn) / 2, page[1] + v * (page[3] - page[1]) + (bw * sn + bh * cs) / 2]
        const large = Math.max((s.w * sn + s.h * cs) / bh, (s.w * cs + s.h * sn) / bw) * 1.05
        const cam = camera(from, [mix(from[0], s.w / 2, near), mix(from[1], s.h / 2, near)], large ** near)
        const down = (1 - smooth(0.6, 0.95, t)) * (s.h - floor), level = full ? mix(s.h + 14, -0.45 * s.h, smooth(0.3, 1, full)) : s.h + 99
        words.style.transform = down ? `translateY(${down * cell()}px)` : ''
        words.style.clipPath = full ? `inset(0 0 ${Math.max(0, s.h - level) * cell()}px 0)` : ''
        const done = which === NONE || t < 1 ? 0 : Math.max(0, Math.min(1, (since - 1) / 0.9)), blamed = which === NONE ? -1 : BLOCKS[which][5]
        line.style.visibility = done === 1 && level > row(blamed + 1) ? 'visible' : 'hidden'
        if (done === 1) {
          line.textContent = CSS[which]
          line.style.transform = `translate(${mix(code[0], code[2], stacked ? 0.08 : 0.35) * cell()}px,${row(blamed) * cell()}px)`
        }
        const all = (list) => list.map((v, i) => (i % 2 ? cam.y(v) : cam.x(v)))
        paint(1, s, [
          time, ...all(page), ...all(code), cam.x(body), cam.y(floor + size * 0.02), size * cam.z, ...all(left), ...all(right),
          which, slip, done, blamed, floor + down, level, smooth(0, 0.7, full),
          which !== NONE && Math.hypot(...moved[which]) > 0.02 ? 1 : 0, smooth(0.6, 1, full), which === NONE ? Math.exp(-since * 7) : 0,
          ...BLOCKS.flatMap((_, i) => { const b = spot(i); if (i === over && i !== which) b[0] += Math.sin(time * 45) * 0.004; if (which === NONE) b[1] -= Math.sin(Math.PI * Math.max(0, Math.min(1, (since - i * 0.06) / 0.35))) * 0.06; return b.slice(0, 5) }),
        ])
      },
    })
    if (still) return
    const where = (e) => {
      const o = box.getBoundingClientRect()
      return [(e.clientX - o.left) / cell(), (e.clientY - o.top) / cell()]
    }
    const find = ([x, y]) => {
      const u = (x - page[0]) / (page[2] - page[0]), v = (y - page[1]) / (page[3] - page[1])
      const hit = BLOCKS.findIndex((_, i) => { const [a, b, w, h] = spot(i); return u > a - 0.02 && u < a + w + 0.02 && v > b - 0.03 && v < b + h + (i === which ? 0.09 : 0.03) })
      return hit < 0 ? NONE : hit
    }
    const mends = ([x, y]) => which !== NONE && since > 1.9 && x > code[0] && x < code[2] && Math.abs(y - row(BLOCKS[which][5] + 0.5)) < 9
    host.addEventListener('pointerdown', (e) => {
      const at = where(e), hit = find(at)
      if (e.button) return
      if (mends(at)) { which = NONE; since = 0; return }
      if (hit === NONE) return
      if (hit !== which) crack(hit)
      if (e.pointerType !== 'mouse') return
      held = { at, from: [...moved[hit]] }
      host.setPointerCapture(e.pointerId)
      host.style.cursor = 'grabbing'
    })
    host.addEventListener('pointermove', (e) => {
      const at = where(e)
      if (held) {
        moved[which] = [0, 1].map((i) => held.from[i] + (at[i] - held.at[i]) / (page[i + 2] - page[i]))
        return
      }
      over = e.pointerType === 'mouse' ? find(at) : NONE
      host.style.cursor = mends(at) ? 'pointer' : over === NONE ? '' : 'grab'
    })
    const drop = () => { held = null; host.style.cursor = '' }
    host.addEventListener('pointerup', drop)
    host.addEventListener('pointercancel', drop)
    host.addEventListener('pointerleave', () => { over = NONE })
  }

  // The eyes look where the visitor does.
  function face(box) {
    const s = screen(box, cell), host = box.parentElement, words = $('h2', host)
    let time = 0, x = 0, y = 0, goal = null
    watch(box, {
      resize() {
        fit(s, box)
        look.bar = place(words, host)
        const space = look.bar[1]
        look.scale = Math.min(s.w * 0.43 / 92, space * 0.74 / 84)
        look.off = Math.min(s.w * 0.25, look.scale * 62)
        look.ey = space * 0.56
        look.fang = Math.min(s.h - look.bar[3] - 8, (look.bar[2] - look.bar[0]) * (small() ? 0.42 : 0.17))
        look.dot = look.scale * 3.4
        look.doty = look.ey - look.scale * 56
      },
      frame(dt) {
        const t = part(INTO), off = flight.on && (part(DIVE) < 1 || t >= 1)
        host.classList.toggle('off', off)
        if (off) return
        time += dt
        const [gx, gy] = t ? [0, 0] : goal ?? [Math.sin(time * 0.9), Math.sin(time * 1.7) * 0.5]
        const k = 1 - Math.exp(-dt * 9)
        x += (gx - x) * k
        y += (gy - y) * k
        const beat = time % 4.6, open = !still && !t && beat > 4.36 ? Math.max(0.06, Math.abs(beat - 4.48) / 0.12) : 1
        // The button that sticks out of the phone, until its red is all there is.
        const { scale, bar } = look, mid = s.w / 2
        const red = [mid - look.off + (x * 11 + 2 + 40 * 0.28) * scale, look.ey + (4 + y * 6 + 68 * 0.05) * scale]
        const near = t ** 1.4, cam = camera(red, [mix(red[0], mid, near), mix(red[1], s.h / 2, near)], Math.max(s.h / (4.6 * scale), s.w / (15 * scale)) ** near)
        cam.words(words, flight.on ? smooth(DIVE[1], DIVE[1] + 0.12, flight.at) * (1 - smooth(0.2, 0.5, t)) : 1)
        paint(2, s, [
          time, x, y, cam.x(mid), look.off * cam.z, cam.y(look.ey), scale * cam.z, cam.x(bar[0]), cam.y(bar[1]), cam.x(bar[2]), cam.y(bar[3]),
          look.fang * cam.z, open, look.dot * cam.z, cam.y(look.doty),
        ])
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

  // Four measured runs of docs/performance.md. The first goes at its real pace; the others are shown as long.
  const LONG = 6.37
  const race = { turn: () => {}, choose: () => {} }
  function stairs(box) {
    const s = screen(box, cell), host = box.parentElement, foot = $('.foot', host), title = $('h2', mirror)
    const runs = [...host.querySelectorAll('.run')].map((e) => {
      const read = (side) => [...e.querySelectorAll(`.${side} b`)].map((b) => {
        const [, n, unit] = b.textContent.match(/^([\d.,]+)(.*)$/), digits = n.split('.')[1]?.length ?? 0
        return { b, text: b.textContent, value: +n.replace(',', ''), show: (v) => v.toLocaleString('en-US', { minimumFractionDigits: digits, maximumFractionDigits: digits }) + unit }
      })
      return { e, theirs: read('theirs'), ours: read('ours') }
    })
    const words = [foot, $('.how', host), ...runs.map((r) => r.e)]
    let time = 0, which = 0, run = still ? LONG : -0.4, picked = false, steps
    const show = (i) => {
      which = i
      runs.forEach((r, k) => r.e.classList.toggle('on', k === i))
      if (!still) run = -0.4
    }
    race.choose = (i) => { picked = true; show(i); if (still) this_.frame(0) }
    const this_ = {
      resize() {
        fit(s, box)
        const under = place(foot, host)[1], many = 12, size = small() ? Math.min(56, s.h * 0.135) : Math.min(s.h * 0.215, s.w * 0.145)
        const land = Math.min(size * 0.95, s.w * 0.21), wide = Math.min((s.w / 2 - land - 3 - (small() ? size * 0.55 : 0)) / many, s.h * 0.075)
        const top = size * 1.5 + (small() ? 62 : 6)
        steps = [s.w / 2, top, land, wide, (small() ? under - top - 8 : Math.min((under - top) * 1.45, s.h - 14 - top)) / many, many, size]
      },
      frame(dt) {
        time += dt
        const off = flight.on && part(FLOOD) < 1, clear = flight.on ? part(DRAIN) : 1, pour = part(POUR)
        host.classList.toggle('off', off)
        poured()
        // Unseen, but the keyboard has to find them.
        if (off) { run = -0.4; for (const e of words) dissolve(e, 1); return }
        const front = pour ? mix(-0.3 * s.h, s.h * 1.02, smooth(0, 1, pour)) : -s.h
        title.style.visibility = flight.on && title.getBoundingClientRect().bottom > front * cell() ? 'hidden' : ''
        for (const e of words) dissolve(e, smooth(0.7, 1, clear) * (1 - smooth(0, 0.3, pour)))
        if (clear > 0.5) run += dt
        // Whoever scrolls on sees how it ended.
        if (pour) run = Math.max(run, LONG + 0.9)
        if (run > LONG + 3.8 && !pour) {
          if (!picked) race.turn((which + 1) % runs.length)
          show(picked ? which : (which + 1) % runs.length)
        }
        const { e, theirs, ours } = runs[which], at = Math.max(0, run) / LONG, share = ours[0].value / theirs[0].value
        const done = [Math.min(1, at), Math.min(1, at / share)]
        ;[theirs, ours].forEach((list, k) => list.forEach((n) => {
          const text = done[k] === 1 ? n.text : n.show(n.value * done[k])
          if (n.b.textContent !== text) n.b.textContent = text
        }))
        e.classList.toggle('won', done[1] === 1)
        // As much to carry as the run has taken so far.
        const load = (list, k, none) => (list[1] ? Math.sqrt(list[1].value / 2033) * 1.25 * (0.45 + 0.55 * done[k]) : none)
        const night = at < share ? 0 : still ? 1 : Math.min(1, (at - share) * LONG / 0.12)
        host.classList.toggle('night', night > 0.5)
        paint(3, s, [
          time, ...steps, ...done, load(theirs, 0, 1), load(ours, 1, 0), night, still ? 0 : Math.max(0, run - LONG), place(foot, host)[1] - 5,
          clear < 1 ? mix(-0.45 * s.h, s.h + 14, clear * clear) : s.h + 99, front, split(), clear,
        ])
      },
    }
    show(0)
    back(host, 4.8)
    watch(box, this_)
  }

  // The lid slides away as the coffin comes up. Whoever takes the commands puts the lights out for a while.
  const night = { fall: () => {} }
  function coffin(box) {
    const s = screen(box, cell), host = box.parentElement, words = $('.coffin', host)
    let time = 0, up = still ? 1 : 0, dark = -1, whole = -1, goal = null, at, size
    night.fall = () => { if (!still) dark = 0 }
    addEventListener('pointermove', (e) => { const o = box.getBoundingClientRect(); goal = [(e.clientX - o.left) / cell(), (e.clientY - o.top) / cell()] })
    watch(box, {
      resize() {
        fit(s, box)
        at = place(words, host)
        size = small() ? 150 : Math.min(at[1] * 1.9, 210)
      },
      frame(dt) {
        time += dt
        const o = words.getBoundingClientRect(), left = document.documentElement.scrollHeight - innerHeight - scrollY
        const t = still ? 1 : Math.max(0, Math.min(1, Math.max((innerHeight * 0.80 - o.top) / (innerHeight * 0.42), 1.1 - left / (innerHeight * 0.4))))
        up = t < 0.55 ? 0 : Math.min(1, up + dt / 1.2)
        const stands = small() ? 1 : 0, x = stands ? s.w / 2 : at[0] + (at[2] - at[0]) * 0.64
        const rim = stands ? at[1] : at[1] + (at[3] - at[1]) * 0.11 * (0.64 - 0.24) / 0.76
        const free = Math.min(100, t * t * 150)
        if (dark >= 0) dark += dt
        if (dark > 5.6) { dark = -1; whole = 0; up = 0.4; night.over() }
        if (whole >= 0) whole += dt
        const rise = whole < 0 ? 0 : smooth(0, 0.25, whole) * (1 - smooth(2.3, 2.7, whole))
        if (whole > 2.7) whole = -1
        // The lamp flickers before it dies, and before it burns again.
        const out = dark >= 0 && !(dark < 0.34 ? dark % 0.17 < 0.09 : dark > 5.3 && dark % 0.13 < 0.06)
        document.documentElement.classList.toggle('dark', out)
        words.style.clipPath = free >= 100 ? '' : stands ? `inset(0 0 ${100 - free}% 0)` : `inset(0 ${100 - free}% 0 0)`
        paint(4, s, [time, ...at, stands, x, rim - size * mix(0.055 * ease(up) - 0.16 * (1 - ease(up)) + Math.sin(time * 1.3) * 0.006, 0.34, rise), size, rim, t, split(), out ? dark : -1, ...(goal ?? [s.w / 2, s.h / 2]), rise])
      },
    })
  }

  // The face comes first, because the way into the head ends in it.
  const paints = { face, wall, trace, race: stairs, coffin }
  for (const [name, start] of Object.entries(paints)) start($(`[data-picture=${name}]`))
  return { race, night }
}
