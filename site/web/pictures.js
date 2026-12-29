// Runs the pictures that ../src/night.blood paints: when they are seen, 24 times a second like film, and once if motion is reduced.
const FILM = 1000 / 24
// The scroll flight's length in screens, as in site.css: 860svh less the one that is seen.
const FILM_LONG = 7.6
import { castle, climb, game } from './castle.js'
import { around, qmul } from './depth.js'
import { rooms } from './rooms.js'

const $ = (selector, from = document) => from.querySelector(selector)

export async function pictures(module, still) {
  const { exports: wasm } = await WebAssembly.instantiate(module, {})
  wasm.__wasm_call_ctors?.()
  const running = new Set()
  let last = 0, scrolled = -1, deep = null, maze = null, ending = null
  const loop = (now) => {
    if (!running.size) { last = 0; return }
    requestAnimationFrame(loop)
    // Nobody sees them behind the film or the game.
    if ($('.cinema, .arena')) { last = now; return }
    // Film runs at 24 pictures a second, but scrolling has to feel direct.
    const moves = scrollY !== scrolled || flight.moves
    if (now - last < (moves || (deep && flight.at < FILM_LONG) || maze?.seen || ending?.seen ? 4 : FILM - 4)) return
    const dt = last ? Math.min(0.1, (now - last) / 1000) : FILM / 1000
    last = now
    scrolled = scrollY
    flight.read(dt)
    pace(now)
    lean += (leans - lean) * (1 - Math.exp(-dt * 4))
    for (const p of running) p.frame(dt)
    deep?.show()
    ending?.show()
  }

  // A machine that can't keep up gets coarser light.
  let since = 0, frames = 0
  const pace = (now) => {
    const it = maze?.seen ? maze : ending?.seen ? ending : flight.at < FILM_LONG ? deep : null
    if (!it || now - since > 4000) { since = now; frames = 0; return }
    if (++frames < 40) return
    if ((now - since) / frames > 26) it.slower()
    since = now
    frames = 0
  }

  // Scrolling moves the film. Blood drowns the wall and runs off over the seesaw in the crypt. Under that somebody reads, and the longer
  // paper fills the picture until it is the sky over the stairs, where the grounds of the comparison run down. `at` counts screens.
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
  const FLOOD = [0.06, 0.75], DRAIN = [0.75, 1.2], DOWN = [2.15, 3.05], PAPER = [2.9, 4.45], INTO = [4.6, 5.15], SHOW = [5.15, 5.45]
  const POUR = [6.5, 6.95]
  const part = ([from, to], at = flight.at) => Math.max(0, Math.min(1, (at - from) / (to - from)))
  flight.fit()
  flight.read(0)
  // Where there is a graphics chip and room to scroll, the scenes up to the comparison have depth.
  const stage = $('.stage')
  if (flight.on) {
    const canvas = Object.assign(document.createElement('canvas'), { className: 'depth', ariaHidden: 'true' })
    deep = castle(canvas)
    if (deep) {
      stage.prepend(canvas)
      document.documentElement.classList.add('castle')
      new ResizeObserver(() => { canvas.style.width = `${Math.ceil(stage.clientWidth / cell()) * cell()}px`; canvas.style.height = `${Math.ceil(stage.clientHeight / cell()) * cell()}px` }).observe(stage)
      addEventListener('resize', () => { if (!flight.on) location.reload() })
    }
  }
  // Seen from a little to the side of where the page is, as the pointer moves
  const eye = (h) => [stage.clientWidth / 2 + lean * stage.clientWidth * 0.05, h * 0.42, h * 1.4]
  let lean = 0, leans = 0
  if (deep) addEventListener('pointermove', (e) => { leans = e.pointerType === 'mouse' ? e.clientX / innerWidth - 0.5 : 0 })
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
      const go = () => { if (flight.on && Math.abs(flight.at - at) > 0.4) scrollTo({ top: film.offsetTop + at / FILM_LONG * (film.offsetHeight - innerHeight), behavior: 'instant' }) }
      // Once now, and once after the browser has gone to where the button seemed to be.
      host.style.transform = ''
      go()
      requestAnimationFrame(() => requestAnimationFrame(go))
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
    new ResizeObserver(() => { picture.resize(); if (still || !running.has(picture)) { picture.frame(0); deep?.show(); ending?.show() } }).observe(box)
    if (still) return
    new IntersectionObserver(([e]) => {
      if (!e.isIntersecting) { running.delete(picture); return }
      const idle = !running.size
      running.add(picture)
      if (idle) requestAnimationFrame(loop)
    }).observe(box)
  }

  const values = wasm.blood_alloc(1024, 16) >>> 0
  const small = () => innerWidth <= 760
  const cell = () => (small() ? 2 : 3)
  function paint(scene, s, v) {
    new Float32Array(wasm.memory.buffer, values, v.length).set(v)
    const n = s.w * s.h
    wasm.paint_picture(scene, s.w, s.h, values, v.length, s.ptr + n * 4, n * 3, s.ptr, n)
    s.show()
  }
  // In the castle a scene has no canvas of its own, but the same grid.
  const grid = (box) => (deep ? { w: 0, h: 0 } : screen(box, cell))
  function fit(s, box) {
    if (!s.canvas) { s.w = Math.ceil(box.clientWidth / cell()); s.h = Math.ceil(box.clientHeight / cell()); return }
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
        const t = part(FLOOD), off = flight.on && t >= 1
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
        const jaw = does === 1 ? 0.7 + 0.5 * Math.sin(time * 15) : does === 3 ? 1.1 : 1, level = mix(s.h + 14, -0.45 * s.h, smooth(0, 1, t))
        words.style.clipPath = t ? surface(s, level, time) : ''
        paint(0, s, [
          time, ...at, turn, (foot[0] + lunge) / c, foot[1] / c, tall, ease(shown), 0, 0, hand[0] / c, hand[1] / c,
          at[0] - vx * fly / c, at[1] - vy * fly / c, jaw, flash, does === 3 ? 0 : 0.85, ...corners.flat().map((v) => v / c),
          ...(t ? [level, 1 - smooth(0, 0.75, t)] : []),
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
        if (e.button || e.target.closest('a, button') || (e.pointerType !== 'mouse' && !near(e))) return
        host.setPointerCapture(e.pointerId)
        does = 1
        host.style.cursor = 'grabbing'
      })
      // A finger on the head takes it. Everywhere else it scrolls.
      host.addEventListener('touchstart', (e) => { if (e.touches.length === 1 && !e.target.closest('a, button') && near(e.touches[0])) e.preventDefault() }, { passive: false })
      host.addEventListener('pointerup', drop)
      host.addEventListener('pointercancel', drop)
      host.addEventListener('pointerleave', () => { if (does !== 1) goal = null })
    }
    back(host, 0)
    watch(box, picture)
  }

  // What stays dry of an element that covers the whole picture. The waves are those of `blood` in ../src/night.blood.
  function surface(s, level, time) {
    const c = cell(), points = ['0 0', '100% 0']
    for (let x = s.w; x > -4; x -= 4) points.push(`${x * c}px ${Math.max(0, level + Math.sin(x * 0.035 + time * 2.3) * 3 + Math.sin(x * 0.012 - time * 1.3) * 7 + Math.sin(x * 0.11 + time * 4) * 1.2) * c}px`)
    return `polygon(${points.join()})`
  }
  // Every figure stands in index.html, and nowhere else. A range counts as its middle.
  const number = (text) => { const all = text.replace(/,/g, '').match(/[\d.]+/g).map(Number); return all.reduce((a, b) => a + b) / all.length }
  const pair = (scene) => ['.theirs', '.ours'].map((side) => number($(`${scene} .run ${side} b`).textContent))
  for (const li of document.querySelectorAll('.more li')) {
    const bars = [...li.querySelectorAll('.bar b')], all = bars.map((b) => number(b.textContent))
    bars.forEach((b, i) => b.style.setProperty('--of', all[i] / Math.max(...all)))
  }
  const TASKS = $('.names').dataset.tasks.split(', '), TOKENS = ['.theirs', '.ours'].map((side) => $(`.read .run ${side}`).dataset.tokens.split(' ').map(Number))
  const ENDS = TOKENS.map((list) => list.map((_, i) => list.slice(0, i + 1).reduce((a, b) => a + b)))
  // He reads both papers at the same pace. Ours ends long before. A visitor can pull them through his hands, and the head tears off what is
  // clicked. More comes, as long as there is more.
  function read(box) {
    const s = grid(box), host = box.parentElement, foot = $('.foot', host), names = $('.names', host), run = $('.run', host)
    const labels = TOKENS.map((_, k) => TASKS.map((text) => names.appendChild(Object.assign(document.createElement('span'), { textContent: text, className: k ? 'red' : '' }))))
    const words = [foot, run]
    let time = 0, auto = 0, floor, size, body, papers, lost = 0, tail, was = 0, lift = 0, idle = 0, flown = 9, target = [0, 0], from = [0, 0], each = 0.3, look_ = 0
    const pulls = [0, 1].map(() => ({ by: 0, v: 0, cut: 1e5 }))
    let scraps = []
    const over = (x, y) => (papers && y < floor ? [0, 1].findIndex((k) => x > papers[k * 2] - 3 && x < papers[k * 2 + 1] + 3 && y > from[k] && y < from[k] + Math.min(pulls[k].cut, ENDS[k][3] * each + tail)) + 1 : 0)
    // A piece that is gone falls in sheets, and turns as it falls.
    const tear = (k, y) => {
      flown = 0
      target = [(papers[k * 2] + papers[k * 2 + 1]) / 2, y]
      const wide = papers[k * 2 + 1] - papers[k * 2], long = wide * 1.25, begins = y - from[k], ends = Math.min(pulls[k].cut, ENDS[k][3] * each + tail, floor + 30 - from[k])
      pulls[k].cut = begins
      for (let b = begins; b < ends - 4 && scraps.length < 14; b += long) {
        const l = Math.min(long, ends - b)
        scraps.push({ k, long: l, begins: b, x: target[0], y: from[k] + b + l / 2, z: -3 - scraps.length * 2, vx: (Math.random() - 0.5) * floor * 0.9, vy: -floor * (0.25 + Math.random() * 0.5), turn: 0, lean: 0, w: (Math.random() - 0.5) * 6, f: 2 + Math.random() * 5, age: 0 })
      }
    }
    // A finger scrolls the page here, so it only taps.
    let mouse = false
    host.addEventListener('pointerdown', (e) => { mouse = e.pointerType === 'mouse' }, { capture: true })
    host.addEventListener('pointermove', (e) => { mouse = e.pointerType === 'mouse' }, { capture: true })
    host.addEventListener('touchstart', () => { mouse = false }, { capture: true, passive: true })
    if (!still && deep) host.addEventListener('click', (e) => { if (mouse) return; const o = host.getBoundingClientRect(), x = (e.clientX - o.left) / cell(), y = (e.clientY - o.top) / cell(), k = over(x, y); if (k) { idle = 0; tear(k - 1, y) } })
    const hand = touch(host, (x, y) => (mouse && deep ? over(x, y) : 0), { tap: (k, x, y) => tear(k - 1, y) })
    watch(box, {
      resize() {
        fit(s, box)
        floor = place(foot, host)[1] - (small() ? 8 : 10)
        const narrow = matchMedia('(max-width: 1000px) and (orientation: portrait)').matches, figures = place($('.theirs', host), host)
        size = Math.min(narrow ? (floor - figures[3]) * 0.96 : floor * 0.82, s.w * (small() ? 0.90 : 0.55))
        body = s.w / 2
        // The figures stand beside the papers, or on them where there is no room.
        const room = s.w / 2 - (narrow ? 4 : figures[2] + 6), gap = Math.min(size * 0.36, room * 0.55), wide = Math.min(size * 0.42, room - gap)
        papers = [body - gap - wide, body - gap, body + gap, body + gap + wide]
        tail = floor * 0.75
        deep?.shaft.build(box.clientWidth, box.clientHeight, floor * cell(), (ENDS[0][3] * 0.30 + tail) * cell())
        for (const l of labels.flat()) l.style.width = `${wide * cell() - (small() ? 10 : 28)}px`
      },
      frame(dt) {
        const near = part(INTO), down = flight.on ? part(DOWN) : 1, off = !down || near >= 1
        host.classList.toggle('off', off)
        slide(host, 1 - down)
        if (off) { for (const e of words) dissolve(e, 1); return }
        time += dt
        auto = (auto + dt / 9) % 1.35
        const p = still ? 1 : flight.on ? part(PAPER) : Math.min(1, auto), all = ENDS[0][3]
        // Without motion all of both papers is in view.
        each = still ? (floor - 14) / (all * 1.02) : 0.30
        const at = floor - size * 0.62
        const end = still ? 0 : tail, wall = still ? 10 : mix(floor * 0.86, at - all * each - tail * 0.35, p)
        idle = hand.held || Math.abs(p - was) > 1e-4 ? 0 : idle + dt
        pulls.forEach((q, k) => {
          const least = wall - floor * 0.86, most = wall + ENDS[k][3] * each + end - floor * 0.05
          if (hand.held === k + 1) { q.y ??= hand.at[1] + q.by; q.by = q.y - hand.at[1]; q.v = -hand.vy } else {
            q.y = undefined
            q.by += q.v * dt
            q.v *= Math.exp(-dt * 1.7)
            if (idle > 2.2) q.by *= Math.exp(-dt * 2.2)
          }
          if (q.by < least || q.by > most) { q.by = Math.max(least, Math.min(most, q.by)); q.v = 0 }
          const went = from[k] - (wall - q.by)
          from[k] -= went
          const full = ENDS[k][3] * each + end
          q.cut = near ? full : Math.min(full, flown > 0.35 ? Math.max(q.cut, -from[k]) + dt * floor * 1.5 + Math.max(0, went) : q.cut)
          if (near) q.by *= Math.exp(-dt * 9)
        })
        // Left alone, it bites by itself.
        if (deep && idle > 2.5 && !near && down === 1) { idle = -1.6; const k = Math.sin(time * 7) > 0.2 && over((papers[2] + papers[3]) / 2, floor * 0.5) ? 1 : 0, y = floor * (0.35 + 0.25 * Math.random()); if (over((papers[k * 2] + papers[k * 2 + 1]) / 2, y)) tear(k, y) }
        flown += dt
        for (const c of scraps) {
          c.age += dt
          c.vy += (floor * 1.5 - c.vy * 1.4) * dt
          c.vx += (Math.sin(c.age * c.f + c.begins) * floor * 1.6 - c.vx * 1.6) * dt
          c.x += c.vx * dt; c.y += c.vy * dt; c.turn += c.w * dt * 0.5; c.lean = Math.sin(c.age * c.f) * Math.min(1, c.age * 2) * 1.2
        }
        scraps = scraps.filter((c) => c.y < floor * 1.4)
        // The paper has run through his fingers.
        const gone = at > from[1] + Math.min(pulls[1].cut, ENDS[1][3] * each + end * 0.12)
        run.classList.toggle('won', at > wall + ENDS[1][3] * each + end * 0.12 && !still)
        lost += ((gone ? 1 : 0) - lost) * (dt ? 1 - Math.exp(-dt * 6) : 1)
        const rub = (k) => Math.sin(time * 9 + k * 2) * (p > 0 && p < 1 && !still ? 1.2 : 0)
        const left = [papers[1] - 5 + rub(0), at + rub(1)], right = [mix(papers[2] + 5 + rub(2), body + size * 0.33, lost), mix(at + rub(3), floor - size * 0.30, lost)]
        const spot = [(papers[0] + papers[1]) / 2, at + tail * 0.1], cam = camera(spot, [mix(spot[0], s.w / 2, near), mix(spot[1], s.h / 2, near)], (s.w / (papers[1] - papers[0]) * 1.5) ** near)
        const head = [body, floor - size * 0.985 + Math.sin(time * 1.6) * size * 0.008]
        for (const e of words) dissolve(e, 1 - smooth(0, 0.25, near))
        labels.forEach((list, k) => list.forEach((l, i) => {
          const y = from[k] + (i ? ENDS[k][i - 1] : 0) * each, room = TOKENS[k][i] * each * cell()
          l.style.transform = `translate(${(papers[k * 2] + (small() ? 2.5 : 5)) * cell()}px,${(y + 3) * cell()}px)`
          l.style.visibility = near || (flown < 0.4 && Math.abs(y + 8 - target[1]) < size * 0.35) || y + 3 + l.offsetHeight / cell() > floor || y + 3 + l.offsetHeight / cell() > from[k] + pulls[k].cut || room < l.offsetHeight + 8 || y < -20 ? 'hidden' : ''
        }))
        if (deep) {
          const c = cell(), H = box.clientHeight, look = eye(H), px = (v) => v * c, tall = floor * 0.80 * c, z = -H * 0.30, bob = Math.sin(time * 1.6) * H * 0.008
          const neck = [px(body), floor * c * 0.40 + bob, z], pull = Math.max(0, Math.min(1, Math.abs(p - was) / Math.max(dt, 0.004) * 1.6 + Math.max(...pulls.map((q) => Math.abs(q.v))) / floor * 0.12)), size = Math.min(tall * 0.36, px(papers[2] - papers[1]) * 0.62)
          was = p
          // Out through the paper, and home again
          const goes = flown < 0.13 ? smooth(0, 0.13, flown) : 1 - smooth(0.2, 0.62, flown), side = Math.sign(px(target[0]) - neck[0]) || 1, past = smooth(0.08, 0.24, flown) * goes
          const headAt = [mix(neck[0], px(target[0]) + side * size * 0.5 * (past * 2 - 1), goes), mix(neck[1], px(target[1]), goes) - past * size * 0.3, mix(neck[2], size * 0.6, goes)]
          look_ += ((hand.at ? limit((px(hand.at[0]) - neck[0]) / (box.clientWidth * 0.5), 0.8) : Math.sin(time * 0.8) * 0.35) - look_) * (1 - Math.exp(-dt * 7))
          lift += (pull - lift) * (1 - Math.exp(-dt * (pull > lift ? 7 : 1.6)))
          const zoom = cam.z, to = [mix(spot[0], s.w / 2, near), mix(spot[1], s.h / 2, near)]
          const shift = [near ? look[0] - px(spot[0]) + (px(to[0]) - look[0]) / zoom : 0, (near ? look[1] - px(spot[1]) + (px(to[1]) - look[1]) / zoom : 0) + (1 - down) * H, look[2] - look[2] / zoom]
          deep.ask({ ...deep.shaft.ask({
            time, papers: papers.map(px), wall: px(wall), from: from.map(px), cuts: pulls.map((q) => px(q.cut)), each: px(each), ends: ENDS, end: px(end), headAt, size, tall, lift, lost, tilt: look_ + goes * side * 0.5, roll: goes * side * Math.sin(flown * 14) * 0.7,
            scraps: scraps.map((v) => ({ k: v.k, q: qmul(around(0, 0, 1, v.turn), around(1, 0.3, 0, v.lean)), at: [px(v.x), px(v.y), v.z], long: px(v.long), begins: px(v.begins) })), line: small() ? 10 : 15,
            body: [neck[0], neck[1] + tall * 0.985 + size * 0.30, z], hands: [[px(left[0]) - 4, px(left[1]), 6], [mix(px(right[0]) + 4, neck[0] + tall * 0.32, lost), mix(px(right[1]), neck[1] - tall * 0.25, lost), mix(6, z, lost)]],
          }), cell: c, eye: look, shift, share: down < 1 ? smooth(0.25, 0.9, down) : 1 })
        } else paint(2, s, [
          time, cam.x(body), cam.y(floor), size * cam.z, cam.x(left[0]), cam.y(left[1]), cam.x(right[0]), cam.y(right[1]), ...papers.map(cam.x), cam.y(wall), each * cam.z, end * cam.z, cam.z,
          cam.x(head[0]), cam.y(head[1]), -0.10 - 0.05 * Math.sin(time * 1.2) + (lost > 0.5 ? 0 : 0.10 * Math.sin(time * 0.8)), ...ENDS.flat(),
        ])
      },
    })
  }

  // The CI suite, at its real pace. Either runner can be picked up and set down higher or lower, and the head knocks down whoever is clicked.
  // Who comes up first still doesn't get the light if he is Chromium's.
  const [LONG, OURS] = pair('.race')
  function stairs(box) {
    const s = grid(box), host = box.parentElement, foot = $('.foot', host), more = $('.more', host), figures = $('.run', host), words = [foot, figures], next = $('h2', mirror)
    let time = 0, steps, since = still ? 0 : -1, over = 0, flown = 9, target = [0, 0], lit = still ? 1 : 0
    // Seconds that each has climbed, and how far he is off the stairs
    const run = still ? [LONG, OURS] : [-0.4, -0.4], TOTAL = [LONG, OURS], carry = [[0, 0], [0, 0]], SIDE = [-1, 1]
    const come = (k) => Math.max(0, Math.min(1, run[k] / TOTAL[k]))
    const stands = (k) => { const size = steps[6], [x, y] = climb(steps, come(k), size * (k ? 0.02 : 0.75)); return [steps[0] + SIDE[k] * x, y] }
    const again = () => { run[0] = run[1] = -0.4; since = -1; over = lit = 0; for (const c of carry) c[0] = c[1] = 0 }
    const hit = (k) => { const at = stands(k); flown = 0; target = [at[0] + carry[k][0], at[1] + carry[k][1] - steps[6] * 0.55] }
    const hand = touch(host, (x, y) => {
      if (!steps || part(SHOW) < 1 || part(POUR)) return 0
      const far = [0, 1].map((k) => { const at = stands(k); return (k ? come(1) === 1 : since >= 0) ? 1e9 : Math.hypot(x - at[0] - carry[k][0], (y - at[1] - carry[k][1] + steps[6] * 0.5) * 0.8) }), k = far[0] < far[1] ? 0 : 1
      return far[k] < Math.max(steps[6] * 0.75, 18) ? k + 1 : 0
    }, { tap: (k, x, y) => { hit(k - 1); knocked = k } })
    let knocked = 0
    watch(box, {
      resize() {
        fit(s, box)
        const under = place(foot, host)[1], many = 12, size = small() ? Math.min(56, s.h * 0.135, (under - 80) / 2) : Math.min(s.h * 0.215, s.w * 0.145) * (deep ? 1.2 : 1)
        const land = Math.min(size * 0.95, s.w * 0.21), wide = Math.min((s.w / 2 - land - 3 - (small() ? size * 0.55 : 0)) / many, s.h * 0.075)
        const top = size * (deep && !small() ? 1.3 : 1.5) + (small() ? 62 : 6)
        steps = [s.w / 2, top, land, wide, (small() ? under - top - 8 : Math.min((under - top) * 1.45, place(more, host)[1] - 5 - top)) / many, many, size]
        deep?.stairs.build(box.clientWidth, box.clientHeight)
      },
      frame(dt) {
        time += dt
        const shows = flight.on ? part(SHOW) : 1, pour = part(POUR), off = flight.on && part(INTO) < 1
        host.classList.toggle('off', off)
        poured()
        const front = pour ? mix(-0.3 * s.h, s.h * 1.02, smooth(0, 1, pour)) : -s.h
        next.style.visibility = flight.on && next.getBoundingClientRect().bottom > front * cell() ? 'hidden' : ''
        if (off) { if (!still) again(); for (const e of words) dissolve(e, 1); return }
        for (const e of words) dissolve(e, smooth(0.3, 1, shows) * (1 - smooth(0, 0.4, pour)))
        flown += dt
        for (const k of [0, 1]) {
          const at = stands(k), size = steps[6]
          if (hand.held === k + 1) {
            // Where he would stand under the pointer
            const rest = Math.max(0.7, Math.min(steps[5], ((Math.max(0, SIDE[k] * (hand.at[0] - steps[0])) - steps[2]) / steps[3] + (hand.at[1] + size * 0.5 - steps[1]) / steps[4]) / 2))
            run[k] = (1 - rest / (steps[5] + 1)) * TOTAL[k]
            const now = stands(k), to = [hand.at[0] - now[0], hand.at[1] + size * 0.5 - now[1]]
            carry[k] = carry[k].map((v, i) => v + at[i] - now[i]).map((v, i) => v + (to[i] - v) * (1 - Math.exp(-dt * 18)))
          } else {
            carry[k] = carry[k].map((v) => v * Math.exp(-dt * 13))
            if (shows > 0.5 && run[k] < TOTAL[k]) run[k] = Math.min(TOTAL[k], run[k] + dt)
          }
        }
        if (knocked && flown > 0.12) {
          const k = knocked - 1, was = stands(k)
          run[k] = 0
          const now = stands(k)
          carry[k] = [was[0] - now[0], was[1] - now[1]]
          knocked = 0
        }
        const done = [come(0), come(1)]
        // Up there he finds the head, and it doesn't want him.
        if (done[0] === 1 && since < 0) { since = 0; if (done[1] < 1) { hit(0) } }
        if (since >= 0 && !still) since += dt
        lit = done[1] === 1 ? (still ? 1 : Math.min(1, lit + dt / 0.12)) : 0
        if (done[1] === 1 && since >= 0 && (over += dt) > 3.8 && !still) again()
        figures.classList.toggle('won', done[1] === 1)
        const night = lit, strike = [...target, flown < 0.12 ? smooth(0, 0.12, flown) : 1 - smooth(0.12, 0.5, flown)]
        host.classList.toggle('night', night > 0.5)
        if (deep) {
          const c = cell()
          deep.ask({ ...deep.stairs.ask({ time, steps: steps.map((v, i) => (i === 5 ? v : v * c)), theirs: done[0], ours: done[1], carry: carry.map((p) => p.map((v) => v * c)), strike: [strike[0] * c, strike[1] * c, strike[2]], night, since: Math.max(0, since), cell: c }), cell: c, eye: eye(box.clientHeight), bleach: 1 - shows, front: pour ? front : undefined, split: pour ? split() / c * cell() : 0 })
        } else paint(3, s, [
          time, ...steps, ...done, 1, 0, night, still ? 0 : Math.max(0, since), place(foot, host)[1] - 5, shows, front, split(),
        ])
      },
    })
  }
  // A scene that has scrolled `by` screens away.
  function slide(host, by) { host.style.transform = by ? `translateY(${by * innerHeight}px)` : '' }

  // What a visitor's pointer does to the things of a scene, in cells. `hit` says what is there, if anything. A mouse can point without
  // pressing. A finger takes what it touches, and scrolls everywhere else.
  function touch(host, hit, { take = () => {}, tap = () => {} } = {}) {
    const it = { at: null, held: 0, idle: 99, vx: 0, vy: 0 }
    if (still) return it
    let from = null, last = 0, rest = 0
    const where = (e) => { const o = host.getBoundingClientRect(); return [(e.clientX - o.left) / cell(), (e.clientY - o.top) / cell()] }
    const under = (e) => (e.target.closest?.('.foot a, a, button') ? 0 : hit(...where(e)))
    const leave = (ms) => { clearTimeout(rest); rest = setTimeout(() => { it.at = null }, ms) }
    host.addEventListener('pointermove', (e) => {
      if (e.pointerType !== 'mouse' && !it.held) return
      const at = where(e), dt = Math.max(1, e.timeStamp - last) / 1000
      if (it.at) { const k = Math.min(1, dt * 24); it.vx += ((at[0] - it.at[0]) / dt - it.vx) * k; it.vy += ((at[1] - it.at[1]) / dt - it.vy) * k }
      last = e.timeStamp
      it.at = at
      if (!it.held) { host.style.cursor = under(e) ? 'grab' : ''; leave(5000) }
    })
    host.addEventListener('pointerdown', (e) => {
      const what = e.button ? 0 : under(e)
      if (!what) return
      from = [where(e), e.timeStamp]
      it.at = from[0]
      it.vx = it.vy = 0
      it.held = what
      clearTimeout(rest)
      host.setPointerCapture(e.pointerId)
      host.style.cursor = 'grabbing'
      take(what, ...it.at)
    })
    const drop = (e) => {
      if (!it.held) return
      const what = it.held, at = where(e)
      if (e.timeStamp - last > 90) it.vx = it.vy = 0
      it.held = 0
      host.style.cursor = ''
      if (e.type === 'pointerup' && e.timeStamp - from[1] < 260 && Math.hypot(at[0] - from[0][0], at[1] - from[0][1]) * cell() < 12) tap(what, ...at)
      if (e.pointerType === 'mouse') leave(5000); else it.at = null
    }
    host.addEventListener('pointerup', drop)
    host.addEventListener('pointercancel', drop)
    host.addEventListener('pointerleave', () => { if (!it.held) it.at = null })
    // Taking a thing marks no text.
    host.addEventListener('mousedown', (e) => { if (it.held) e.preventDefault() })
    host.addEventListener('touchstart', (e) => { const f = e.touches[0]; if (e.touches.length === 1 && under({ target: e.target, clientX: f.clientX, clientY: f.clientY })) e.preventDefault() }, { passive: false })
    return it
  }

  // Memory is weight: both coffins can be taken, and the same pull lifts one easily and the other hardly. Whenever Chromium's comes down on its
  // end of the plank, ours flies.
  function weigh(box) {
    const s = grid(box), host = box.parentElement, foot = $('.foot', host), figures = $('.run', host), words = [foot, figures]
    const [HEAVY, LIGHT] = pair('.weigh'), SHARE = LIGHT / HEAVY, BIG = 1, OWN = 2, PULL = 520
    let time = 0, floor, half, tall, high, tilt, less, idle, since, power, turn, from, big, own, head, front, landed
    const sits = (at, size) => [s.w / 2 + Math.cos(turn) * at + Math.sin(turn) * size / 2, floor - high + Math.sin(turn) * at - Math.cos(turn) * size / 2]
    const seat = (what) => (what === BIG ? sits(-half + tall * (small() ? 1.2 : 1.15), tall * 1.03) : sits(half - less * 1.3, less * 1.05))
    // Chromium's hangs over the plank by `lift`, and `off` to the side. Ours sits on it, or flies, or is held.
    const start = () => {
      turn = tilt; from = tilt; since = -1; power = 1; idle = 0; landed = false
      big = { lift: floor, v: 0, off: 0, vo: 0, at: [0, 0] }
      own = { does: 'sits', at: seat(OWN), v: [0, 0], turn: tilt, w: 0, near: 0, out: 0, age: 0 }
      front = 0
      head = null
    }
    const launch = (much) => {
      const g = floor * 2.6, v = Math.sqrt(2 * g * Math.min(floor * 0.52 * much, floor * 1.3)), long = 2 * v / g
      Object.assign(own, { does: 'home', v: [0, -v], w: Math.PI * 2 * Math.max(1, Math.round(long)) / long, age: 0, long })
    }
    // Back onto the plank, whole turns on the way
    const back_ = () => {
      const g = floor * 2.6, to = seat(OWN), long = 0.75, whole = Math.round((own.turn - turn) / (Math.PI * 2)) * Math.PI * 2 + turn
      Object.assign(own, { does: 'home', v: [(to[0] - own.at[0]) / long, (to[1] - own.at[1]) / long - g * long / 2], w: (whole - own.turn) / long, age: 0, long })
    }
    const hand = touch(host, (x, y) => {
      if (!own) return 0
      if (Math.hypot(x - own.at[0], y - own.at[1]) < Math.max(less * 1.5, 14) || (head && Math.hypot(x - head[0], y - head[1]) < tall * 0.35 && !hand.at)) return OWN
      return Math.abs(x - big.at[0]) < tall * 1.2 && Math.abs(y - big.at[1]) < tall * 0.62 ? BIG : 0
    }, {
      take(what) { if (what === OWN) { own.does = 'held' } },
      tap(what) { if (what === OWN) { own.does = 'flies'; own.age = 0; own.v = [(Math.random() - 0.5) * floor * 2, -floor * 1.9]; own.w = 9 } else big.v = floor * 0.75 },
    })
    watch(box, {
      resize() {
        fit(s, box)
        floor = place(foot, host)[1] - (small() ? 6 : 8)
        tall = Math.min(s.w * (small() ? 0.19 : 0.17), floor * 0.36) * (!deep ? 1 : small() ? 1.3 : 1.15)
        half = Math.min(s.w * (small() ? 0.46 : 0.36), tall * 2.4)
        high = half * (small() ? 0.24 : 0.20)
        tilt = Math.asin(high / half)
        less = tall * (deep ? Math.cbrt(SHARE) : Math.sqrt(SHARE))
        start()
        if (still) { big.lift = 0; since = 4; turn = -tilt; own.at = seat(OWN); own.turn = turn }
        deep?.crypt.build(box.clientWidth, box.clientHeight, floor * cell())
      },
      frame(dt) {
        const clear = flight.on ? part(DRAIN) : 1, down = flight.on ? part(DOWN) : 0, off = flight.on && (part(FLOOD) < 1 || down >= 1)
        host.classList.toggle('off', off)
        slide(host, -down)
        if (off) { if (!still) start(); for (const e of words) dissolve(e, 1); return }
        time += dt
        for (const e of words) dissolve(e, smooth(0.6, 1, clear))
        idle = hand.held || hand.at ? 0 : idle + dt
        // Left alone, the head lifts it a little and lets go.
        const shows = idle > 3 && big.lift < tall ? (idle - 3) % 7 : 9, lifts = hand.held === BIG || shows < 1.5, g = floor * 2.6
        for (let i = 0, d = dt / 4; i < 4 && dt && clear === 1; i++) {
          const rests = seat(BIG)
          if (lifts) {
            const to = hand.held === BIG ? [limit(hand.at[0] - rests[0], tall * 1.1), Math.max(0, Math.min(floor * 0.62, rests[1] - hand.at[1]))] : [0, tall * 0.9]
            big.v += ((to[1] - big.lift) * PULL * SHARE * 0.55 - big.v * 7) * d
            big.vo += ((to[0] - big.off) * PULL * SHARE * 0.55 - big.vo * 7) * d
          } else {
            big.v -= (big.lift > 0 ? g : 0) * d
            big.vo += (-big.off * 90 - big.vo * 15) * d
          }
          big.lift += big.v * d
          big.off += big.vo * d
          if (big.lift <= 0) {
            if (big.v < -floor * 0.35) { from = turn; since = 0; power = Math.min(1.9, (big.v / floor) ** 2 / 4.6); if (own.does === 'sits') launch(Math.max(0.25, power)) }
            big.lift = 0
            if (big.v < 0) big.v = 0
          }
          if (big.lift > tall * 0.06) { turn += (tilt - turn) * (1 - Math.exp(-d * 6)); from = turn } else if (since >= 0) { since += d; turn = -tilt + (from + tilt) * Math.exp(-since * 15) * Math.abs(Math.cos(since * 9)) }
          own.age += d
          if (own.does === 'sits') { own.at = seat(OWN); own.turn = turn }
          else if (own.does === 'held' && hand.held === OWN) {
            for (const k of [0, 1]) { own.v[k] += ((hand.at[k] - own.at[k]) * PULL - own.v[k] * 34) * d; own.at[k] += own.v[k] * d }
            own.turn += (Math.round(own.turn / Math.PI / 2) * Math.PI * 2 + limit(own.v[0] / floor * 0.35, 0.9) - own.turn) * (1 - Math.exp(-d * 14))
          } else {
            if (own.does === 'held') { own.does = 'flies'; own.age = 0; own.w = limit(own.v[0] / floor * 4, 14); own.v = own.v.map((v) => limit(v, floor * 5)) }
            own.v[1] += g * d
            own.at = own.at.map((v, k) => v + own.v[k] * d)
            own.turn += own.w * d
            if (own.does === 'home') { if (own.age >= own.long) { own.does = 'sits'; landed = true } } else {
              const r = less * 0.62, side = less * 1.1
              if (own.at[1] > floor - r) { own.at[1] = floor - r; own.w = own.v[0] / r * 0.7; own.v = [own.v[0] * 0.86, -own.v[1] * 0.58] }
              if (own.at[0] < side || own.at[0] > s.w - side) { own.at[0] = Math.max(side, Math.min(s.w - side, own.at[0])); own.v[0] *= -0.7; own.w *= -1 }
              // It bounces off the heavy one, which doesn't care.
              const dx = own.at[0] - big.at[0], dy = own.at[1] - big.at[1]
              if (Math.abs(dx) < tall * 1.1 && Math.abs(dy) < tall * 0.5 && own.age > 0.05) { if (Math.abs(dx) / 1.1 > Math.abs(dy) * 2) own.v[0] = Math.sign(dx) * Math.abs(own.v[0]) * 0.8; else { own.v[1] = Math.sign(dy) * Math.max(Math.abs(own.v[1]) * 0.7, floor * 0.3); own.at[1] = big.at[1] + Math.sign(dy) * tall * 0.5 } }
              if (own.age > 2.6) back_()
            }
          }
        }
        big.at = seat(BIG)
        big.at = [big.at[0] + big.off, big.at[1] - big.lift]
        figures.classList.toggle('heavy', since >= 0)
        figures.classList.toggle('won', landed || still)
        const lifted = Math.min(1, big.lift / tall), sways = mix(turn, limit(big.vo / floor * 0.2, 0.2) + (lifts ? Math.sin(time * 34) * 0.008 : 0), Math.min(1, lifted * 3))
        const up = own.does === 'home' && own.long !== 0.75 ? 4 * Math.min(1, own.age / own.long) * (1 - Math.min(1, own.age / own.long)) : 0
        own.near += (up - own.near) * (dt ? 1 - Math.exp(-dt * 20) : 1)
        // The head rides on ours, points where the visitor points, and bites into what he takes.
        const size = tall * 0.62, rides = (at, a, far) => [at[0] + Math.sin(a) * far, at[1] - Math.cos(a) * far]
        const to = lifts ? rides(big.at, sways, tall * 0.36) : hand.at && !hand.held ? hand.at : rides(own.at, own.turn, less * 0.5 + size * 0.44), free = lifts || (hand.at && !hand.held)
        head = head && dt ? head.map((v, k) => v + (to[k] - v) * (1 - Math.exp(-dt * (free ? 16 : 40)))) : to
        // What moves freely does so in front of the plank, and the lamp is never inside of wood.
        const eased = dt ? 1 - Math.exp(-dt * 14) : 1
        front += ((free ? 1 : hand.held ? 0.4 : 0) - front) * eased
        own.out += ((own.does === 'held' || own.does === 'flies' ? 1 : 0) - own.out) * eased
        const shake = still || since < 0 || since > 0.35 || big.lift ? 0 : (0.35 - since) * 26 * Math.min(1.5, power)
        ;(deep ? deep.canvas : box).style.transform = shake ? `translate(${Math.sin(time * 90) * shake}px,${Math.cos(time * 77) * shake}px)` : ''
        if (deep) {
          const c = cell(), H = box.clientHeight
          deep.ask({ ...deep.crypt.ask({ time, mid: box.clientWidth / 2, half: half * c, turn, rise: high * c, big: big.at.map((v) => v * c), leans: sways, tall: tall * c, own: own.at.map((v) => v * c), less: less * c, spin: own.turn, head: head.map((v) => v * c), nods: free ? 0 : own.turn, size: size * c, front: front * tall * c * 0.8, out: own.out * tall * c * 0.75, up: own.near, since: big.lift > 0 && since > 2.6 ? -1 : since }),
            cell: c, eye: eye(H), level: clear < 1 ? mix(-0.45 * s.h, s.h + 14, clear * clear) : undefined, shift: [0, -down * H, 0], share: 1 - smooth(0.1, 0.75, down) })
        } else paint(1, s, [
          time, floor, s.w / 2, half, turn, high, ...big.at, tall, sways, ...own.at, less, own.turn, size * mix(1, 1.8, own.near),
          since > 0 && !still ? since : -1, clear < 1 ? mix(-0.45 * s.h, s.h + 14, clear * clear) : s.h + 99, clear,
        ])
      },
    })
  }

  // Six living pictures. The one under the pointer hurries. A face opens its eyes in the dark, and hangs among them.
  const ART = ['cause', 'views', 'calls', 'login', 'test', 'slow'], WAKE = [-0.3, 0.05], OUT = [0.2, 0.85], ALONG = [0.9, 1.5]
  function gallery(box) {
    const s = screen(box, cell), host = box.parentElement, show = host.parentElement, tiles = [...host.querySelectorAll('li')], list = $('ul', host)
    const clocks = tiles.map((_, i) => (still ? 2.3 : i * 0.7)), haste = tiles.map(() => 1), face = tiles.findIndex((e) => e.dataset.art === 'views')
    let over = -1, at
    watch(box, {
      resize() {
        fit(s, box)
        at = tiles.map((e) => { const [x0, y0, x1, y1] = place(e, host); return [x0, y0, x1, y1, place($('q', e), host)[1]] })
        // What the wall has moved up at its end is not left empty.
        show.style.marginBottom = `${flight.on ? Math.min(0, innerHeight - host.offsetHeight) : 0}px`
      },
      frame(dt) {
        const seen = flight.on ? -show.getBoundingClientRect().top / innerHeight : 9
        // On a phone the wall may be higher than the picture.
        const more = flight.on ? Math.max(0, host.offsetHeight - innerHeight) * smooth(0, 1, part(ALONG, seen)) : 0
        host.style.transform = more ? `translateY(${-more}px)` : ''
        clocks.forEach((_, i) => {
          haste[i] += ((i === over ? 2.6 : 1) - haste[i]) * (1 - Math.exp(-dt * 8))
          clocks[i] += dt * haste[i]
        })
        const out = smooth(0, 1, part(OUT, seen)), near = 1 - out, view = Math.min(s.h, innerHeight / cell()), f = at[face], from = [(f[0] + f[2]) / 2, (f[1] + f[4]) / 2]
        const cam = camera(from, [mix(from[0], s.w / 2, near), mix(from[1], view / 2, near)], (Math.max(s.w / (f[2] - f[0]), view / (f[4] - f[1])) * 1.02) ** near)
        dissolve(list, smooth(0.8, 1, out))
        paint(5, s, [-0.12 * s.h * out, split(), smooth(0, 1, part(WAKE, seen)), ...at.flatMap((v, i) => [...v.map((n, k) => (k % 2 || k === 4 ? cam.y(n) : cam.x(n))), clocks[i], ART.indexOf(tiles[i].dataset.art)])])
      },
    })
    if (still) return
    tiles.forEach((e, i) => {
      e.addEventListener('pointerenter', () => { over = i })
      e.addEventListener('pointerleave', () => { over = -1 })
    })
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
        paint(4, s, [time, ...at, stands, x, rim - size * mix(0.055 * ease(up) - 0.16 * (1 - ease(up)) + Math.sin(time * 1.3) * 0.006, 0.34, rise), size, rim, t, maze ? 0 : matchMedia('(max-width: 1000px) and (orientation: portrait)').matches ? 2 : 4, out ? dark : -1, ...(goal ?? [s.w / 2, s.h / 2]), rise])
      },
    })
  }

  // The same hall in depth, behind the page's words. The page ends in it too: there `end` paints, and whoever takes the commands puts the
  // lights out, until he stands there with his head on.
  function hall(box, end) {
    const it = (end ?? deep).hall, host = box.parentElement, words = $(end ? '.coffin' : '.words', host), titles = [...host.querySelectorAll('.step')], play = game(it)
    let time = 0, goal = null, wide, high, ground, look = [0, 0], rest = 0, dark = -1
    if (end) {
      night.fall = () => { dark = 0; for (const e of [words, document.documentElement]) e.classList.add('dark') }
      new IntersectionObserver(([e]) => { end.seen = e.isIntersecting }).observe(host)
    }
    watch(box, {
      resize() {
        ;[wide, high] = [host.clientWidth, host.clientHeight]
        if (end) { const c = cell(); end.canvas.style.width = `${Math.ceil(wide / c) * c}px`; end.canvas.style.height = `${Math.ceil(high / c) * c}px` }
        ground = place($(end ? '.lines' : '.ground', host), host, 1)[1]
        const em = parseFloat(getComputedStyle(titles[0]).fontSize), at = wide * (small() ? 0.72 : 0.78)
        // Anton's letters stand 0.076 em over the bottom of a line that is 1 em high.
        const rows = titles.map((e) => { const [x, , , low] = place(e, host, 1); return [e.textContent, x + parseFloat(getComputedStyle(e).paddingLeft), low - em * 0.076] })
        it.build(wide, high, ground, em, rows, small(), [at + wide * 0.01, ground * 0.2, ground * (small() ? 0.2 : 0.24)])
        play.fit({ w: wide, ground, tall: ground * 0.8, at, rest: small() ? [wide * 0.5, ground * 0.3] : [wide * 0.36, ground * 0.45], look: [wide / 2, ground / 2, ground * 1.5] })
      },
      frame(dt) {
        const t = end ? 0 : part(FLOOD), off = t >= 1
        host.classList.toggle('off', off)
        if (off) return
        time += dt
        if (dark >= 0 && (dark += dt) > 2.7) { dark = -1; words.classList.remove('dark'); document.documentElement.classList.remove('dark'); play.crown(); setTimeout(night.over, 2600) }
        const to = goal ? [goal[0] / wide - 0.5, goal[1] / ground - 0.5] : [Math.sin(time * 0.3) * 0.3, 0], c = cell(), level = t ? mix(high / c + 14, -0.45 * high / c, smooth(0, 1, t)) : undefined
        look = look.map((v, i) => v + (to[i] - v) * (1 - Math.exp(-dt * 3)))
        words.style.clipPath = t ? surface({ w: wide / c }, level, time) : ''
        play.step(dt, goal, t > 0)
        ;(end ?? deep).ask(it.ask({ time, cell: c, eye: [wide / 2 + look[0] * wide * 0.045, ground * (0.5 + look[1] * 0.05), ground * 1.5], head: play.head, body: play.body, fright: play.fright, flash: play.flash, worn: play.worn, level, dark, goal }))
      },
    })
    const where = (e) => { const o = host.getBoundingClientRect(); return [e.clientX - o.left, e.clientY - o.top] }
    const to = (e) => {
      goal = where(e)
      clearTimeout(rest)
      if (play.does !== 1) rest = setTimeout(() => { goal = null }, e.pointerType === 'mouse' ? 9000 : 1500)
    }
    const drop = (e) => { play.drop(); host.style.cursor = ''; if (e.pointerType !== 'mouse') goal = null }
    host.addEventListener('pointermove', to)
    host.addEventListener('pointerdown', (e) => {
      if (e.button || e.target.closest('a, button, code, .code, .lines') || (e.pointerType !== 'mouse' && !play.near(...where(e)))) return
      to(e)
      host.setPointerCapture(e.pointerId)
      play.take()
      host.style.cursor = 'grabbing'
    })
    // A finger on the head takes it. Everywhere else it scrolls.
    host.addEventListener('touchstart', (e) => { if (e.touches.length === 1 && !e.target.closest('a, button') && play.near(...where(e.touches[0]))) e.preventDefault() }, { passive: false })
    host.addEventListener('pointerup', drop)
    host.addEventListener('pointercancel', drop)
    host.addEventListener('pointerleave', () => { if (play.does !== 1) goal = null })
    if (!end) back(host, 0)
  }

  // The features as rooms of the castle, side by side and one under another, with one pinned window to look through. The words of each stand
  // on it and move with it. DWELL and TRAVEL are in screens; .rooms .show in site.css is as long as they add up to, and one more.
  const DWELL = 0.7, TRAVEL = 0.5
  function dungeon(box) {
    const host = box.parentElement, show = host.parentElement, words = [...host.querySelectorAll('li')], canvas = Object.assign(document.createElement('canvas'), { className: 'depth' })
    const it = rooms(canvas)
    if (!it) return gallery(box)
    document.documentElement.classList.add('rooms')
    box.append(canvas)
    const says = words.map((e) => { const o = Object.assign(document.createElement('div'), { className: 'says' }); o.ariaHidden = 'true'; e.prepend(o); return o })
    let w, h, floor, goal = null, rest = 0, u = 0, pressed = null, said = ''
    let freeze = 0, turned = 0
    maze = { seen: false, slower: it.slower }
    const where = (e) => { const o = host.getBoundingClientRect(); return [e.clientX - o.left, e.clientY - o.top] }
    const picture = {
      resize() {
        ;[w, h] = [host.clientWidth, host.clientHeight]
        const c = cell()
        canvas.style.width = `${Math.ceil(w / c) * c}px`
        canvas.style.height = `${Math.ceil(h / c) * c}px`
        floor = h - Math.max(...words.map((e) => e.offsetHeight))
        words.forEach((e) => e.style.setProperty('--long', `${floor}px`))
        it.build(w, h, floor, small())
      },
      frame(dt) {
        const o = show.getBoundingClientRect(), gone = -o.top / innerHeight, n = words.length - 1
        maze.seen = o.top < innerHeight && o.bottom > 0
        const k = Math.max(0, Math.min(n, Math.floor(gone / (DWELL + TRAVEL)))), to = Math.max(0, Math.min(n, k + Math.max(0, (gone - k * (DWELL + TRAVEL) - DWELL) / TRAVEL)))
        u += (to - u) * (dt ? 1 - Math.exp(-dt * 14) : 1)
        if (Math.abs(to - u) < 0.0008) u = to
        // A blow that sits stops time for a moment, and the last one turns black and white around.
        for (const what of it.news()) {
          freeze = Math.max(freeze, { hit: 0.045, break: 0.09, win: 0.1 }[what] ?? 0)
          if (what === 'win') { turned = 0.07; words[it.active]?.classList.add('beaten') }
        }
        freeze -= dt
        turned -= dt
        // Nobody plays in the first room before it has come up.
        it.step(freeze > 0 ? dt * 0.04 : dt, gone > -0.35 ? u : -0.4, goal)
        const front = gone < 0.4 ? h / cell() * mix(0.3, -0.3, smooth(-0.2, 0.4, gone)) : undefined
        words.forEach((e, i) => { const [x, y] = it.at(i, u); e.style.transform = `translate(${x.toFixed(1)}px,${y.toFixed(1)}px)` })
        const line = it.line()
        if (it.active >= 0 && line !== said) { said = line; says[it.active].replaceChildren(...(line ? [Object.assign(document.createElement('span'), { textContent: line })] : [])) }
        words.forEach((e, i) => { if (i !== it.active || !it.won) e.classList.remove('beaten') })
        const shake = it.show(u, { cell: cell(), front, split: front === undefined ? 0 : split(), turned: turned > 0 })
        canvas.style.transform = shake > 0.03 ? `translate(${(Math.sin(last * 0.09) * shake * 7).toFixed(1)}px,${(Math.cos(last * 0.07) * shake * 9).toFixed(1)}px)` : ''
      },
    }
    watch(box, picture)
    const free = () => { clearTimeout(rest); rest = setTimeout(() => { goal = null }, 6000) }
    host.addEventListener('pointermove', (e) => { if (e.pointerType === 'mouse' || pressed) { goal = where(e); pressed || free() } })
    host.addEventListener('pointerdown', (e) => {
      if (e.button || e.target.closest('a, button') || (e.pointerType !== 'mouse' && !it.near(...where(e)))) return
      goal = where(e)
      clearTimeout(rest)
      pressed = [goal, performance.now()]
      host.setPointerCapture(e.pointerId)
      host.style.cursor = 'grabbing'
      it.hold()
    })
    const drop = (e) => {
      if (!pressed) return
      const at = where(e), [from, since] = pressed, click = e.type === 'pointerup' && performance.now() - since < 260 && Math.hypot(at[0] - from[0], at[1] - from[1]) < 12
      pressed = null
      host.style.cursor = ''
      it.release(click, ...at)
      if (e.pointerType !== 'mouse') goal = null; else free()
    }
    host.addEventListener('pointerup', drop)
    host.addEventListener('pointercancel', drop)
    host.addEventListener('pointerleave', () => { if (!pressed) goal = null })
    // A tap sends it there; a finger on it takes it; everywhere else a finger scrolls.
    host.addEventListener('click', (e) => { if (e.pointerType !== 'mouse' && !it.near(...where(e))) { goal = where(e); it.dart(...goal); clearTimeout(rest); rest = setTimeout(() => { goal = null }, 1600) } })
    host.addEventListener('touchstart', (e) => { if (e.touches.length === 1 && !e.target.closest('a, button') && it.near(...where(e.touches[0]))) e.preventDefault() }, { passive: false })
  }

  // Where the scenes have depth, so has the last one.
  function finale(box) {
    const canvas = Object.assign(document.createElement('canvas'), { className: 'depth' }), end = castle(canvas)
    if (!end) return coffin(box)
    document.documentElement.classList.add('ends')
    box.append(canvas)
    ending = end
    hall(box, end)
  }

  const paints = { wall: deep ? hall : wall, read, race: stairs, weigh, gallery: deep ? dungeon : gallery, coffin: deep ? finale : coffin }
  for (const [name, start] of Object.entries(paints)) start($(`[data-picture=${name}]`))
  // Rooms make the page longer, so a link to something under them has to be followed again.
  if (location.hash.length > 1 && performance.getEntriesByType('navigation')[0]?.type === 'navigate') document.getElementById(location.hash.slice(1))?.scrollIntoView({ behavior: 'instant' })
  return { night }
}
