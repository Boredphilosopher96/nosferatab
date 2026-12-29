// The features: rooms of the castle, one for each. The head does the work: it follows the pointer, a click makes it dart there, and it can
// be thrown. Whoever only watches sees it work by itself.
import { Mesh, around, limb, mix, place3, qmul, smooth, spun, times } from './depth.js'
import { bodies, near, toward, tools } from './castle.js'

const { sin, cos, PI, min, max, hypot, abs, exp, floor: down, sign, random } = Math
const FOLLOWS = 0, HELD = 1, DARTS = 2, FLIES = 3
const BLACK = [0, 0, 0], lit = (v) => ({ kind: 5, tone: [0, v, 3] }), scaled = (x, y, z) => new Float32Array([x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1])
const limit = (v, by) => max(-by, min(by, v))
// Something that swings back
class Spring {
  constructor(at = 0, k = 160, c = 9) { Object.assign(this, { at, v: 0, k, c }) }
  step(to, dt) { for (let i = 0; i < 3; i++) { this.v += ((to - this.at) * this.k - this.v * this.c) * dt / 3; this.at += this.v * dt / 3 } return this.at }
}

export function rooms(canvas) {
  const kit = tools(canvas)
  if (!kit) return null
  const { p, cube, ball, cone, sharp, box } = kit
  const disc = p.mesh(new Mesh().turned([[-.5, .001], [-.5, 1], [.5, 1], [.5, .001]], 28)), ring = p.mesh(new Mesh().sheet(Array.from({ length: 25 }, (_, i) => Array.from({ length: 9 }, (_, j) => { const a = i / 24 * PI * 2, b = j / 8 * PI * 2; return [cos(a) * (1 + .22 * cos(b)), sin(a) * (1 + .22 * cos(b)), .22 * sin(b)] })), false))
  const bell = p.mesh(new Mesh().turned([[0, .001], [.02, .12], [.1, .2], [.3, .3], [.62, .38], [.85, .52], [.95, .66], [1, .66], [.96, .56], [.5, .30]], 22))
  // The size of a room, its floor, and the size of the head
  const world = { w: 1, h: 1, f: 1, small: false, size: 1 }
  const head = { at: [0, 0, 0], v: [0, 0, 0], w: [0, 0, 0], q: [0, 0, 0, 1] }, body = { x: 0, v: 0, hands: [[0, 0, 0], [0, 0, 0]] }
  let does = FOLLOWS, since = 0, shell = [], active = -1, entered = 0, idle = 9, time = 0, aim = [0, 0], bumped = 0, fright = 0, taken = false, spent = false, eye = [0, 0, 1]
  const slab = (x, y, z, w, h, d, more) => box(x - w / 2, y - h / 2, z - d / 2, x + w / 2, y + h / 2, z + d / 2, more)
  const block = (l, more) => ({ mesh: cube, model: times(spun(l.q, ...l.at), scaled(l.half[0] * 2, l.half[1] * 2, l.half[2] * 2)), ...more })
  // Blocks that can come loose, in a room of their own
  const heap = () => {
    const env = {
      pieces: [], get head() { return head }, get size() { return world.size }, get big() { return world.f }, get floor() { return world.f }, get held() { return does === HELD }, get flying() { return does !== HELD },
      get wide() { return world.w }, edge: (x) => x, noise(much) { fright = min(1, fright + much) },
    }
    const b = bodies(env)
    return {
      ...b, env,
      add(x, y, z, w, h, d, more) { const l = { at: [x, y, z], home: [x, y, z], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0], half: [w / 2, h / 2, d / 2], loose: 0, row: 0, ...more }; l.m = max(.25, w * h / 4 / (world.size ** 2 * .16)); l.beads = b.beads(l); env.pieces.push(l); return l },
      step(dt, touch = true) {
        for (const l of env.pieces) if (l.falls !== undefined && (l.falls -= dt) < 0) { l.falls = undefined; b.loosen(l) }
        const loose = env.pieces.filter((l) => l.loose === 1)
        for (let s = 0; s < 3; s++) {
          if (touch && does !== FOLLOWS) for (const l of env.pieces) if (l.loose < 2) b.hitByHead(l)
          for (const l of loose) { b.fall(l, dt / 3); l.beads = b.beads(l) }
          for (let i = 0; i < loose.length; i++) for (let j = i + 1; j < loose.length; j++) b.meet(loose[i], loose[j])
        }
        for (const l of env.pieces) if (l.loose === 2) {
          l.from ??= [[...l.at], [...l.q]]
          const t = min(1, l.age = (l.age ?? 0) + dt / .8), k = t * t * (3 - 2 * t)
          l.at = l.from[0].map((v, i) => mix(v, l.home[i], k)); l.q = toward(l.from[1], [0, 0, 0, 1], k)
          if (t === 1) Object.assign(l, { loose: 0, at: [...l.home], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0], from: undefined, age: 0 })
        }
      },
      burst(x, y, much) { for (const l of env.pieces) { b.loosen(l); const d = [l.at[0] - x, l.at[1] - y], far = hypot(...d) + world.size * .4; l.v = [d[0] / far * much, d[1] / far * much - much * .5, much * (.1 + .5 * random())]; l.w = [0, 1, 2].map(() => (random() - .5) * 14) } },
      rise() { for (const l of env.pieces) if (l.loose === 1) { l.loose = 2; l.age = 0; l.from = undefined } },
    }
  }
  // Does the head strike this? Once for each blow; it bounces off.
  const strikes = (x, y, w, h, z) => {
    const r = world.size * .4, dx = max(0, abs(head.at[0] - x) - w / 2), dy = max(0, abs(head.at[1] - y) - h / 2)
    if (bumped > 0 || (does === DARTS && since < .13) || (does === HELD && since < .3) || hypot(dx, dy) > r || abs(head.at[2] - z) > world.size * .9 || hypot(...head.v) < world.f * .8 || does === FOLLOWS || spent) return false
    bumped = .3
    fright = min(1, fright + .3)
    if (does !== HELD) { does = FLIES; since = .55; spent = true; head.v = [head.v[0] * -.25, -world.f * .7, world.f * .5]; head.w = [3, 2, -sign(head.v[0]) * 5] }
    return true
  }
  const nearby = (x, y, far = 1) => hypot(head.at[0] - x, head.at[1] - y) < world.size * far

  // 1. A button that doesn't work. Something clear lies over it: struck, it shows, and struck again it breaks.
  const cause = () => {
    const glass = heap(), press = new Spring(0, 300, 14), knock = new Spring(0, 220, 8)
    let g, state, t, z, works = 0
    return {
      art: 'cause', script: [[.9, .5, .62, 1], [2.3, .5, .60, 1], [3.7, .5, .62, 1], [5.0, .72, .3]], loop: 8.5,
      build() {
        const { w, f, small } = world, pw = small ? w * .84 : min(w * .5, f * 1.0), ph = small ? f * .5 : f * .66, y = f * (small ? .58 : .55)
        z = -f * .30
        g = { x: w / 2, y, w: pw, h: ph, bx: w / 2, by: y + ph * .24, bw: pw * .46, bh: ph * .2 }
        glass.env.pieces.length = 0
        const [nx, ny] = small ? [4, 4] : [6, 4], [sx, sy] = [pw * 1.06 / nx, ph * 1.1 / ny]
        for (let i = 0; i < nx; i++) for (let j = 0; j < ny; j++) glass.add(g.x + (i + .5 - nx / 2) * sx, g.y + (j + .5 - ny / 2) * sy, z + f * .13, sx * .985, sy * .985, f * .018, { row: j })
        this.enter()
      },
      enter() { state = 0; t = 0; works = 0; for (const l of glass.env.pieces) Object.assign(l, { loose: 0, at: [...l.home], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0] }) },
      step(dt) {
        t += dt
        press.step(0, dt); knock.step(0, dt)
        works += ((state === 3 ? 1 : 0) - works) * near(dt, 8)
        if (state < 2 && t > .25 && strikes(g.x, g.y, g.w, g.h, z + world.f * .13)) {
          knock.v = 9
          if (state === 1) glass.burst(head.at[0], head.at[1], world.f * 1.5)
          state++; t = 0
        } else if (state >= 2 && t > .3 && strikes(g.bx, g.by, g.bw, g.bh, z)) { press.v = 14; state = 3; t = 0 }
        if (state >= 2) glass.step(dt, false)
        // The next visitor finds it broken again.
        if (state === 3 && t > 3.4) glass.rise()
        if (state === 3 && t > 4.3) this.enter()
      },
      lines: () => (state === 0 ? [] : ['covered: #save is under div.modal', ...(state > 1 ? ['component Modal (src/Modal.tsx:14)'] : []), ...(state === 3 ? ['click button "Save"'] : [])]),
      draw(things) {
        const { f } = world, back = z - f * .03, k = knock.at * f * .02, bone = lit(mix(2.4, 3, works))
        things.push(slab(g.x, g.y, back + k * .4, g.w, g.h, f * .05, bone), slab(g.x, g.y - g.h * .43, z + k * .4, g.w * .94, g.h * .06, f * .02, lit(0)))
        for (let i = 0; i < 3; i++) things.push(slab(g.x - g.w * .33, g.y - g.h * (.29 - i * .09), z, g.w * (.26 - i * .04), g.h * .035, f * .012, lit(0)), slab(g.x + g.w * .16, g.y - g.h * (.29 - i * .09), z, g.w * (.58 - (i * 7 % 3) * .08), g.h * .035, f * .012, lit(i === 1 ? 2 : 0)))
        const dip = press.at * f * .02
        things.push(slab(g.bx, g.by + g.h * .02, z, g.bw * 1.06, g.bh * 1.2, f * .02, lit(0)), slab(g.bx, g.by, z + f * .035 - dip, g.bw, g.bh, f * .07, lit(2)), slab(g.bx, g.by, z + f * .072 - dip, g.bw * .4, g.bh * .16, f * .006, lit(3)))
        if (state === 0) { const e = f * .008; for (const s of [-1, 1]) things.push(slab(g.x + s * g.w * .53, g.y, z + f * .13, e, g.h * 1.1, e, { ...lit(1.2), dim: false }), slab(g.x, g.y + s * g.h * .55, z + f * .13, g.w * 1.06, e, e, { ...lit(1.2), dim: false })) }
        else for (const l of glass.env.pieces) things.push(block({ ...l, at: state === 1 ? [l.at[0], l.at[1], l.at[2] + knock.at * f * .02 * cos(l.at[0] * .02 + l.at[1] * .03)] : l.at }, { tone: [1, .35, 2.4] }))
      },
    }
  }

  // 2. The page is as wide as the head says. A click turns its lights out.
  const views = () => {
    const parts = [], wide = new Spring(1, 120, 13), shake = new Spring(0, 400, 9)
    let night = 0, dark = false, g, z, bad = 0, seen = false, low = false
    // [kind, share of the full width, height]
    const FLOW = [['bar', 1, .07], ['card', .31, .16], ['card', .31, .16], ['card', .31, .16], ['line', .92, .03], ['line', .97, .03], ['faint', .7, .03], ['table', .62, .13], ['button', .26, .08]]
    return {
      art: 'views', script: [[.4, .82, .5], [1.9, .56, .5], [3.4, .57, .52], [3.9, .84, .44], [5.2, .8, .5, 1], [6.8, .57, .5], [8.2, .7, .5, 1]], loop: 9.2,
      build() {
        const { w, f, small } = world
        z = -f * .30
        g = { x: w / 2, y: f * (small ? .56 : .53), most: small ? w * .86 : min(w * .72, f * 1.35), least: small ? w * .36 : f * .40, h: f * (small ? .60 : .72) }
        parts.length = 0
        for (const [kind, share, high] of FLOW) parts.push({ kind, share, high, x: new Spring(g.x, 190, 11), y: new Spring(g.y, 190, 11), w: new Spring(10, 190, 13), h: new Spring(10, 190, 13) })
        wide.at = g.most
      },
      enter() { dark = false; seen = low = false },
      step(dt) {
        const to = max(g.least, min(g.most, abs(head.at[0] - g.x) * 2 - world.size * .2))
        if (does === DARTS && bumped <= 0 && since > .1) { bumped = 1; dark = !dark; shake.v = 3 }
        const w = wide.step(to, dt), pad = g.most * .025, left = g.x - w / 2 + pad, room = w - pad * 2
        night += ((dark ? 1 : 0) - night) * near(dt, 10)
        shake.step(0, dt)
        let x = 0, y = g.y - g.h / 2 + pad, row = 0
        bad = 0
        for (const q of parts) {
          const full = g.most - pad * 2, cols = room > full * .62 ? 3 : 1, need = q.kind === 'card' ? (cols === 3 ? (room - pad * 2) / 3 : room) : q.kind === 'table' || q.kind === 'button' ? full * q.share : room * q.share, high = q.high * g.h * (q.kind === 'card' && cols === 1 ? .62 : 1)
          if (x && x + need > room + 1) { x = 0; y += row + pad; row = 0 }
          q.x.step(left + x + need / 2, dt); q.y.step(y + high / 2, dt); q.w.step(need, dt); q.h.step(high, dt)
          q.over = q.kind === 'table' && need > room + 2
          if (q.over) bad = 1
          row = max(row, high)
          if (q.kind === 'card') x += need + pad; else { x = 0; y += row + pad; row = 0 }
        }
        if (bad) seen = true
        if (night > .5) low = true
      },
      lines: () => [...(seen ? ['table.orders reaches x=512 of 390'] : []), ...(low ? ['p.note 1.2, needs 4.5: src/note.css:3'] : [])],
      draw(things) {
        const { f } = world, w = wide.at, ground = mix(3, 0, night), ink = night > .5 ? 3 : 0, post = f * .03, hi = g.h * 1.06
        things.push(slab(g.x, g.y, z - f * .03, w, g.h * 1.03, f * .03, night > .5 ? { tone: [.35, 0, .9] } : lit(ground)))
        for (const s of [-1, 1]) things.push(slab(g.x + s * (w / 2 + post / 2), g.y, z, post, hi, f * .1, { tone: [1.2, .3, 2.6] }), slab(g.x + s * (w / 2 + post / 2), g.y, z + f * .055, post * 1.7, f * .14, f * .03, lit(2)))
        for (const s of [-1, 1]) things.push(slab(g.x, g.y + s * hi / 2, z, w + post * 2, post * .7, f * .07, { tone: [1.1, .2, 2.4] }))
        for (const q of parts) {
          const wob = q.over ? sin(time * 38) * f * .004 : 0, y = min(q.y.at, g.y + g.h * .47)
          if (q.y.at > g.y + g.h * .56) continue
          const look = q.over ? lit(2) : q.kind === 'button' ? lit(2) : q.kind === 'faint' ? (night > .5 ? lit(sin(time * 9) > 0 ? 2 : .4) : lit(0)) : lit(ink)
          things.push(slab(q.x.at + wob, y, z + f * (q.over ? .05 : .012), max(2, q.w.at), max(2, q.h.at), f * .03, look))
          if (q.kind === 'card') things.push(slab(q.x.at, y - q.h.at * .16, z + f * .032, q.w.at * .8, q.h.at * .36, f * .012, lit(2)), slab(q.x.at - q.w.at * .12, y + q.h.at * .28, z + f * .032, q.w.at * .55, q.h.at * .1, f * .012, night > .5 ? lit(0) : lit(3)))
          if (q.kind === 'table') for (const i of [-1, 0, 1]) things.push(slab(q.x.at + wob, y + i * q.h.at * .28, z + f * (q.over ? .07 : .032), q.w.at * .92, q.h.at * .09, f * .01, lit(q.over ? 3 : night > .5 ? 0 : 3)))
        }
      },
    }
  }

  // 3. Calls fly to the server and back as bats. One comes back broken. The head eats it, and spits it out as often as you like, without a server.
  const calls = () => {
    const rack = heap(), jolt = new Spring(0, 260, 7), gulp = new Spring(0, 300, 9)
    let bats = [], state = 0, t = 0, next = 0, count = 0, g, z, spat = null, crack = 0
    const fresh = () => { bats = []; state = 0; t = 0; next = .2; count = 0; spat = null; crack = 0; for (const l of rack.env.pieces) Object.assign(l, { loose: 0, at: [...l.home], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0] }) }
    return {
      art: 'calls', script: [[.3, .5, .72], [1.4, .52, .3], [3.6, .5, .45], [5.4, .42, .5, 2], [6.7, .45, .5, 2], [8, .45, .45, 2]], loop: 10.5,
      build() {
        const { w, f, small } = world
        z = -f * .30
        g = { ax: w * (small ? .19 : .17), sx: w * (small ? .84 : .84), y: f * (small ? .60 : .52), w: small ? w * .26 : min(w * .22, f * .42), h: f * (small ? .3 : .44) }
        rack.env.pieces.length = 0
        const n = 6, sh = f * .095, sw = small ? w * .22 : f * .30
        for (let i = 0; i < n; i++) rack.add(g.sx, f - sh * (n - i - .5), z - f * .02, sw, sh * .92, f * .24, { row: i })
        fresh()
      },
      enter: fresh,
      step(dt) {
        t += dt
        jolt.step(0, dt); gulp.step(0, dt)
        crack = max(0, crack - dt * .9)
        const from = [g.ax + g.w * .5, g.y], to = [g.sx - world.f * .12, world.f * .62], high = world.f * .34
        if (state === 0 && (next -= dt) < 0) { next = .72; count++; bats.push({ t: 0, bad: count % 3 === 2, id: count }) }
        for (const b of bats) {
          b.t += dt / 1.25
          const out = b.t < 1, k = out ? b.t : 2 - b.t, up = sin(k * PI) * high * (out ? 1 : .45)
          b.x = mix(from[0], to[0], k); b.y = mix(from[1], to[1], k) - up; b.home = !out
          // It has to be let through to the server first.
          if (state === 0 && b.bad && b.home && nearby(b.x, b.y, .72)) { state = 1; t = 0; gulp.v = 16; bats = bats.filter((o) => o !== b); break }
        }
        bats = bats.filter((b) => { if (b.t > 1.97 && b.bad) { jolt.v = 5; crack = 1 } return b.t < 1.97 })
        if (state === 1 && t > 1.3) { state = 2; t = 0; for (const l of rack.env.pieces) { rack.loosen(l); l.v = [(random() - .3) * world.f * .7, -world.f * .3 * random(), random() * world.f * .6]; l.w = [random() * 4 - 2, random() * 4 - 2, random() * 5] } }
        if (state === 2) {
          // Every click sends the same failure again.
          if (does === DARTS && !spat && since < .12) { spat = { t: 0, x: head.at[0], y: head.at[1] }; gulp.v = 14 }
          if (spat) { spat.t += dt / .42; if (spat.t >= 1 && !spat.hit) { spat.hit = true; jolt.v = 11; crack = 1 } if (spat.t > 2.2) spat = null }
        }
        rack.step(dt, state === 2)
        if (state === 2 && t > 14) fresh()
      },
      // The head stays at its place while it spits.
      still: () => state === 2,
      lines: () => (state === 0 ? [] : ['#4 POST /api/orders: 500', 'sent by save src/cart.ts:18, after click "Save"', ...(state === 2 ? ['mock { "keep": 4 }'] : [])]),
      draw(things) {
        const { f } = world, k = jolt.at * f * .02, turn = around(0, 0, 1, jolt.at * .05), m = (x, y, d, w, h, deep_, look) => ({ mesh: cube, model: times(times(spun(turn, g.ax - k, g.y, z), place3(x, y, d)), scaled(w, h, deep_)), ...look })
        things.push(m(0, 0, -f * .02, g.w, g.h, f * .05, lit(crack > .75 ? 2 : 3)), m(0, -g.h * .43, f * .008, g.w * .94, g.h * .07, f * .02, lit(0)))
        for (let i = 0; i < 4; i++) things.push(m(-g.w * .08, -g.h * (.27 - i * .12), f * .008, g.w * (.7 - (i * 5 % 3) * .1), g.h * .05, f * .012, lit(i === 2 ? 2 : 0)))
        things.push(m(0, g.h * .34, f * .02, g.w * .6, g.h * .16, f * .05, lit(2)))
        if (crack > .05) for (const [x, y, a, l] of [[0, 0, .6, .7], [-.12, .1, -.9, .5], [.16, -.12, 1.5, .5], [.1, .2, -.3, .4]]) things.push({ mesh: cube, model: times(times(spun(turn, g.ax - k, g.y, z), spun(around(0, 0, 1, a), x * g.w, y * g.h, f * .03)), scaled(g.w * l * min(1, crack * 3), f * .012, f * .02)), ...lit(crack > .75 ? 0 : 2) })
        const on = state < 2
        for (const l of rack.env.pieces) {
          things.push(block(l, { tone: [1.1, .15, 2.3] }))
          for (const i of [0, 1, 2]) things.push({ mesh: cube, model: times(times(spun(l.q, ...l.at), place3(l.half[0] * (-.7 + i * .28), 0, l.half[2])), scaled(l.half[0] * .16, l.half[1] * .5, f * .01)), ...lit(on && sin(time * (5 + i * 3) + l.row * 2 + i) > -.2 ? (i ? 3 : 2) : 0) })
        }
        const fly = (b, seed) => kit.bat(things, b.x, b.y, z + f * .1, f * (b.bad ? .12 : .06), sin(time * 21 + seed) * .9, b.bad && (b.home || b.spat) ? lit(3) : { tone: [.3, 0, 1] })
        for (const b of bats) fly(b, b.id)
        if (spat && spat.t < 2.2) { const k_ = spat.t < 1 ? spat.t : max(0, 2 - spat.t), x = mix(head.at[0], g.ax + g.w * .3, k_), y = mix(head.at[1], g.y, k_) - sin(min(1, spat.t) * PI) * f * .06; fly({ x, y, bad: true, spat: true }, 0) }
      },
      swell: () => 1 + gulp.at * .035,
    }
  }

  // 4. Everything flashes because of one block. Out with it.
  const slow = () => {
    const tower = heap(), swing = { a: .5, v: 0 }
    let state = 0, t = 0, beat = 0, red, z, pulse = 0
    const reset = () => { state = 0; t = 0; beat = 0; for (const l of tower.env.pieces) Object.assign(l, { loose: 0, gone: false, at: [...l.home], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0], from: undefined, age: 0, falls: undefined }) }
    return {
      art: 'slow', script: [[.6, .2, .42], [1.7, .62, .66, 1], [4.0, .75, .4]], loop: 8,
      build() {
        const { w, f, small } = world, bw = small ? w * .19 : f * .20, bh = small ? f * .105 : f * .125, x = w * (small ? .56 : .60), rows = 6
        z = -f * .30
        tower.env.pieces.length = 0
        for (let j = 0; j < rows; j++) for (let i = 0; i < 3; i++) {
          const l = tower.add(x + (i - 1 + (j % 2 ? .12 : -.12)) * bw * 1.01, f - (j + .5) * bh * 1.01, z, bw * .97, bh * .97, f * .2, { row: rows - j })
          if (j === 1 && i === 1) { red = l; l.red = true }
        }
        reset()
      },
      enter: reset,
      step(dt) {
        t += dt
        beat += dt
        if (state === 0) { if (beat > .55) { beat = 0; pulse = 1 } }
        pulse *= exp(-dt * 6)
        tower.step(dt, state < 2)
        if (state === 0 && tower.env.pieces.some((l) => l.loose)) {
          state = 1; t = 0
          for (const l of tower.env.pieces) if (!l.loose) l.falls = .05 + (7 - l.row) * .05 + random() * .1
          tower.loosen(red); red.v = [sign(head.v[0] || 1) * world.f * 1.3, -world.f * .9, world.f * .7]; red.w = [4, 6, 8]
        }
        // Without it the rest stands up again, and nothing flashes any more.
        if (state === 1 && t > 2.3) { state = 2; t = 0; tower.rise(); red.gone = true; red.loose = 3 }
        if (state === 2 && t > 7) reset()
        // The clock that all this holds up
        const drag = state === 2 ? 1 : .22
        swing.v += -swing.a * 30 * drag * drag * dt
        swing.a += swing.v * dt
        const e = swing.a ** 2 + (swing.v / (5.5 * drag)) ** 2, fix = 1 + (.25 - e) * dt
        swing.a *= fix; swing.v *= fix
      },
      lines: () => ['Row src/Table.tsx:9 200 times', ...(state ? ["memo can't skip it, because onPick is new each time"] : [])],
      draw(things) {
        const { w, f, small } = world, x = w * (small ? .19 : .22), y = f * .22
        // The clock
        if (!small || w > 500) {
          things.push(slab(x, f * .56, z - f * .2, f * .30, f * .88, f * .16, { tone: [.9, .1, 1.8] }), slab(x, f * .62, z - f * .115, f * .2, f * .6, f * .01, { tone: BLACK }))
        } else things.push(slab(x, f * .56, z - f * .2, w * .24, f * .88, f * .16, { tone: [.9, .1, 1.8] }), slab(x, f * .62, z - f * .115, w * .16, f * .6, f * .01, { tone: BLACK }))
        const face = min(f * .11, w * .1), rod = around(0, 0, 1, swing.a), end = [x - sin(swing.a) * f * .36, y + f * .08 + cos(swing.a) * f * .36, z - f * .10], hand = (a, l) => things.push({ mesh: cube, model: times(spun(around(0, 0, 1, a), x, y, z - f * .08), new Float32Array([f * .01, 0, 0, 0, 0, l, 0, 0, 0, 0, f * .01, 0, 0, -l / 2, 0, 1])), ...lit(0) })
        things.push({ mesh: disc, model: times(spun(around(1, 0, 0, PI / 2), x, y, z - f * .11), scaled(face, f * .04, face)), ...lit(3) }, { mesh: cone, model: limb([x, y + f * .08, z - f * .10], end, f * .006), ...lit(3) }, { mesh: disc, model: times(times(spun(rod, ...end), spun(around(1, 0, 0, PI / 2), 0, 0, 0)), scaled(f * .05, f * .02, f * .05)), ...lit(2) })
        clock += (state === 2 ? 5 : .35) * (1 / 60)
        hand(clock, face * .8); hand(clock / 12, face * .5)
        for (const l of tower.env.pieces) {
          if (l.gone) continue
          const s = 1 + (l.loose ? 0 : pulse * (l.red ? .10 : .05)), big = { ...l, half: l.half.map((v) => v * s) }
          things.push(block(big, l.red ? lit(2) : { tone: [1.1, .25 + pulse * (l.loose ? 0 : 1.6), 2.6] }))
          // What React's own tools draw around whatever has rendered
          things.push({ mesh: cube, model: times(times(spun(l.q, ...l.at), place3(0, 0, l.half[2])), scaled(l.half[0] * 1.1 * s, l.half[1] * .24, f * .01)), ...lit(l.red ? 3 : pulse > .4 && !l.loose ? 3 : 0) })
        }
      },
    }
  }
  let clock = 0

  // 5. Whatever you do here is written down, and a ghost does it again.
  const test = () => {
    const NAMES = ['bell', 'coffin', 'candle'], sway = new Spring(0, 60, 1.6), lid = new Spring(0, 90, 7)
    let did = [], state = 0, t = 0, z, g, burns = false, open = false, ghost = null, done = 0, spark = [0, 0, 0]
    const reset = () => { did = []; state = 0; t = 0; ghost = null; done = 0; burns = open = false }
    const strike = (i, from) => { spark[i] = 1; if (i === 0) sway.v = sign(from || 1) * 7; if (i === 1) open = !open; if (i === 2) burns = !burns }
    return {
      taken: reset, art: 'test', script: [[.8, 0, 0, 1, 0], [2.1, 1, 0, 1, 1], [3.4, 2, 0, 1, 2], [4.6, .5, .3]], loop: 12,
      // The script names things, not places.
      find: (i) => [g[i].x / world.w, g[i].y / world.f],
      build() {
        const { w, f, small } = world, s = small ? min(w * .26, f * .2) : f * .26
        z = -f * .30
        g = [[.2, .50], [.5, .66], [.8, .60]].map(([x, y]) => ({ x: w * (small ? .17 + (x - .2) * 1.1 : .24 + (x - .2) * .87), y: f * (small ? y * .7 + .27 : y), s }))
        reset()
      },
      enter: reset,
      step(dt) {
        t += dt
        sway.step(0, dt); lid.step(open ? 1 : 0, dt)
        spark = spark.map((v) => v * exp(-dt * 5))
        if (state === 0) {
          for (const [i, o] of g.entries()) if (strikes(o.x, o.y, o.s * .8, o.s, z)) { strike(i, head.v[0]); did.push({ i, at: did.length ? t : 0 }); if (did.length === 1) t = 0 }
          if (did.length > 3 || (did.length && t - did.at(-1).at > 2)) { state = 1; t = -.7; done = 0; burns = open = false; did.forEach((d) => { d.at = min(d.at, d === did[0] ? 0 : 99) }) }
        } else if (state === 1) {
          const n = did.findIndex((d) => !d.ok), d = did[n], prev = did[n - 1], start = prev ? prev.at : -.7, o = g[d?.i ?? 0], p0 = prev ? [g[prev.i].x, g[prev.i].y] : [world.w * .5, world.f * .1]
          if (d) {
            const k = max(0, min(1, (t - start) / max(.25, d.at - start))), e = k * k
            ghost = [mix(p0[0], o.x, e), mix(p0[1], o.y, e) - sin(k * PI) * world.f * .14]
            if (k >= 1) { d.ok = true; strike(d.i, o.x - p0[0]) }
          } else if (t > did.at(-1).at + .5) { ghost = null; if (t > did.at(-1).at + 3.2) reset() }
        }
      },
      lines: () => did.map((d) => `${d.ok ? '\u2713 ' : ''}await page.getByRole('button', { name: '${NAMES[d.i]}' }).click()`),
      draw(things) {
        const { f } = world, [b, c, l] = g, stone = { tone: [1.1, .15, 2.4] }
        // A bell on its rope
        const hang = spun(around(0, 0, 1, sway.at * .5), b.x, b.y - b.s * .55, z)
        things.push({ mesh: bell, model: times(hang, scaled(b.s * .78, b.s, b.s * .78)), tone: [1.3, .8 + spark[0] * 1.6, 2.8] }, { mesh: ball, model: times(hang, place3(0, b.s * 1.0, 0, b.s * .13)), ...lit(3) }, box(b.x - f * .006, -f * .1, z - f * .006, b.x + f * .006, b.y - b.s * .5, z + f * .006, { tone: [1, .2, 2] }))
        // A coffin that opens
        const cw = c.s * .62, ch = c.s * 1.05
        things.push(slab(c.x, c.y + ch * .1, z - f * .06, cw * 1.16, ch * 1.16, f * .12, stone), slab(c.x, c.y + ch * .1, z + f * .005, cw, ch, f * .006, { tone: BLACK }))
        for (const s of [-1, 1]) if (lid.at > .3) things.push({ mesh: ball, model: place3(c.x + s * cw * .18, c.y - ch * .12, z + f * .015, c.s * .05), ...lit(3) })
        const door = times(spun(around(0, 1, 0, -lid.at * 1.9), c.x - cw / 2, c.y + ch * .1, z + f * .02), place3(cw / 2, 0, 0))
        things.push({ mesh: cube, model: times(door, scaled(cw, ch, f * .03)), ...lit(spark[1] > .3 ? 3 : 2) }, { mesh: cube, model: times(times(door, place3(0, -ch * .08, f * .018)), scaled(cw * .12, ch * .5, f * .008)), ...lit(0) }, { mesh: cube, model: times(times(door, place3(0, -ch * .16, f * .018)), scaled(cw * .5, ch * .08, f * .008)), ...lit(0) })
        // A candle on a stand
        things.push(box(l.x - l.s * .10, l.y + l.s * .4, z - l.s * .1, l.x + l.s * .1, f, z + l.s * .1, stone), slab(l.x, l.y + l.s * .4, z, l.s * .6, l.s * .08, l.s * .6, stone), { mesh: disc, model: times(place3(l.x, l.y + l.s * .06, z), scaled(l.s * .15, l.s * .62, l.s * .15)), ...lit(3) })
        const flame = burns ? 1 + .15 * sin(time * 17) + spark[2] * .6 : 0
        if (flame) things.push({ mesh: ball, model: times(place3(l.x, l.y - l.s * .42, z), scaled(l.s * .13 * flame, l.s * .24 * flame, l.s * .13 * flame)), ...lit(2) }, { mesh: ball, model: times(place3(l.x, l.y - l.s * .38, z + l.s * .1), scaled(l.s * .06, l.s * .12, l.s * .06)), ...lit(3) })
        else things.push(slab(l.x, l.y - l.s * .28, z, l.s * .02, l.s * .08, l.s * .02, lit(0)))
        if (ghost) kit.ghost(things, around(0, 1, 0, sin(time * 5) * .4), [ghost[0], ghost[1], z + f * .12], world.size * .9)
      },
    }
  }

  // 6. One key, and every gate goes up. The head carries it with its eyes shut.
  const login = () => {
    let state = 0, t = 0, g, z, gates, key, spin = 0
    const reset = () => { state = 0; t = 0; spin = 0; key = [...g.key]; for (const q of gates) { q.up.at = 0; q.up.v = 0 } }
    return {
      art: 'login', deep: true, script: [[.7, .2, .5], [1.9, .3, .3], [2.9, .5, .62, 1], [4.4, .74, .42]], loop: 9.5,
      build() {
        const { w, f, small } = world
        z = -f * .22
        g = { key: [w * (small ? .2 : .2), f * .5, z], lock: [w / 2, f * .60], half: small ? w * .46 : min(w * .34, f * .62), top: f * .10 }
        gates = [-.42, -.95, -1.5].map((d) => ({ z: d * f, up: new Spring(0, 42, 9) }))
        reset()
      },
      enter: reset,
      step(dt) {
        t += dt
        spin += dt * (state === 2 ? 11 : 1.4)
        const bob = sin(time * 2) * world.f * .012
        if (state === 0) { key = [g.key[0], g.key[1] + bob, z]; if (nearby(key[0], key[1], .75)) { state = 1; t = 0 } }
        else if (state === 1) {
          key = [head.at[0] + world.size * .1, head.at[1] + world.size * .42, head.at[2] + world.size * .25]
          if (hypot(head.at[0] - g.lock[0], head.at[1] - g.lock[1]) < world.size * .8 && t > .3) { state = 2; t = 0 }
        } else {
          const n = min(2, down(t / .42)), k = min(1, t / 1.3)
          key = [mix(key[0], g.lock[0], near(dt, 12)), mix(key[1], g.lock[1], near(dt, 12)), mix(z, gates[2].z + world.f * .1, k)]
          gates.forEach((q, i) => q.up.step(i <= n && t > .15 ? 1 : 0, dt))
          if (t > 6) reset()
        }
      },
      shut: () => state === 1,
      lines: () => (state === 0 ? ['login.txt'] : state === 1 ? ['login.txt: sid (hidden), token (hidden)'] : ['login.txt: sid (hidden), token (hidden)', 'signed in']),
      fog: () => (state === 2 ? smooth(.2, 1.6, t) : 0),
      draw(things) {
        const { w, f, small } = world, x = w / 2, L = -f * 2.05
        // The night outside
        things.push({ mesh: disc, model: times(spun(around(1, 0, 0, PI / 2), x, f * .42, L + 4), scaled(f * .62, 4, f * .62)), ...lit(3), dim: false })
        for (const q of gates) {
          const lift = q.up.at * f * .88, bars = small ? 5 : 7, r = f * .016
          // The wall around each gate
          things.push(box(-w * .1, 0, q.z - f * .06, x - g.half, f, q.z, { kind: 1, tone: [.9, .05, 2.2], brick: f * .3 }), box(x + g.half, 0, q.z - f * .06, w * 1.1, f, q.z, { kind: 1, tone: [.9, .05, 2.2], brick: f * .3 }), box(x - g.half, -f * .1, q.z - f * .07, x + g.half, g.top, q.z + f * .02, { tone: [1, .1, 2.3] }))
          for (let i = 0; i < bars; i++) { const bx = x + ((i + .5) / bars * 2 - 1) * g.half; things.push(box(bx - r, g.top - lift, q.z - r, bx + r, f * .95 - lift, q.z + r, { tone: [1.2, .3, 2.6] }), { mesh: sharp, model: limb([bx, f * .95 - lift, q.z], [bx, f * 1.0 - lift, q.z], r * 1.3), tone: [1.2, .3, 2.6] }) }
          for (const y of [.3, .52, .74]) things.push(box(x - g.half, f * y - r - lift, q.z - r * 1.2, x + g.half, f * y + r - lift, q.z + r * 1.2, { tone: [1.2, .3, 2.6] }))
          things.push(slab(x, g.lock[1] - lift, q.z + r, f * .15, f * .17, f * .05, lit(2)), slab(x, g.lock[1] - lift, q.z + r + f * .027, f * .025, f * .07, f * .004, lit(0)))
        }
        // The key
        const s = world.size * .32, m = times(spun(qmul(around(0, 1, 0, state === 2 ? spin : sin(spin) * .7), around(0, 0, 1, state === 0 ? .5 : 0)), ...key), place3(0, 0, 0, s))
        if (state < 2 || t < 1.5) things.push({ mesh: ring, model: times(m, spun([0, 0, 0, 1], -1.0, 0, 0, .55)), ...lit(3), dim: false }, { mesh: cube, model: times(times(m, place3(.45, 0, 0)), scaled(1.9, .2, .2)), ...lit(3), dim: false }, { mesh: cube, model: times(times(m, place3(1.2, .28, 0)), scaled(.18, .5, .2)), ...lit(3), dim: false }, { mesh: cube, model: times(times(m, place3(.85, .22, 0)), scaled(.16, .36, .2)), ...lit(3), dim: false })
      },
    }
  }

  const all = [cause(), views(), calls(), slow(), test(), login()]
  // From room to room: right, down, left, down, right
  const PLACE = [[0, 0], [1, 0], [1, 1], [0, 1], [0, 2], [1, 2]]
  kit.ghost = (things, q, at, size) => { const own = []; kit.head(own, q, at, size); own[0].tone = [0, 0, 3]; own[1].tone = [0, 3, 3]; own[2].tone = [0, 1, 3]; things.push(...own) }

  return {
    slower: p.slower, order: all.map((r) => r.art),
    build(w, h, f, small) {
      Object.assign(world, { w, h, f, small, size: small ? min(w * .26, f * .2) : min(f * .24, w * .16) })
      const wall = new Mesh(), ribs = new Mesh(), tiles = new Mesh(), t = f * .1, L = -f * 1.05, D = -f * 2.05
      for (const [i, z] of [[0, L], [1, D]]) {
        const part = [wall, ribs, tiles].map(() => new Mesh())
        part[0].box(-w * .2, -t, z - t, w * 1.2, f, z)
        for (const s of [0, 1]) part[0].box(s ? w : -w * .055, -t, z, s ? w * 1.055 : 0, f, 0)
        part[2].box(-w * .2, f, z, w * 1.2, f + t, 0)
        // Beams along the ceiling, and pillars in the corners
        for (const k of [.18, .5, .82]) part[1].box(w * k - t * .22, 0, z, w * k + t * .22, t * .45, 0)
        for (const s of [0, 1]) part[1].turned([[f, t * .9], [f - t * .6, t * .9], [f - t, t * .5], [t * 1.4, t * .5], [t * .9, t * .85], [0, t * .85]], 14, () => 1, s ? w - t * .6 : t * .6, z + t * .9)
        if (!i) for (const k of [.2, .5, .8]) part[1].rib([[w * k - f * .16, f * .6, z + 2], [w * k - f * .16, f * .34, z + 2], [w * k - f * .1, f * .22, z + 2], [w * k, f * .14, z + 2], [w * k + f * .1, f * .22, z + 2], [w * k + f * .16, f * .34, z + 2], [w * k + f * .16, f * .6, z + 2]], [0, 0, 1], t * .4, t * .28)
        shell[i] = kit.room(shell[i] ?? [], [{ mesh: part[0], kind: 1, tone: [.9, 0, 2], brick: t * 3 }, { mesh: part[1], tone: [1, .04, 2.3] }, { mesh: part[2], kind: 2, tone: [.85, 0, 2.6], brick: t * 2.1 }])
      }
      for (const r of all) r.build()
      if (!taken) { taken = true; head.at = [w * .5, f * .3, -f * .22]; body.x = w * .9 }
    },
    near: (x, y) => { const k = 1 - head.at[2] / eye[2]; return hypot(eye[0] + (head.at[0] - eye[0]) / k - x, eye[1] + (head.at[1] - eye[1]) / k - y) < world.size * .75 },
    hold() { does = HELD; since = 0; spent = false; idle = 0 },
    // A short press is a click: it darts there.
    release(click, x, y) {
      idle = 0
      if (click) return this.dart(x, y)
      if (does !== HELD) return
      const v = hypot(...head.v), most = world.f * 4
      if (v > most) head.v = head.v.map((n) => n * most / v)
      head.w = [head.v[1] / world.f * 2, head.v[0] / world.f * 2, head.v[0] / world.f * 3]
      does = v > world.f * .6 ? FLIES : FOLLOWS
      since = 0
    },
    dart(x, y) { aim = [x, y]; does = DARTS; since = 0; spent = false; bumped = 0 },
    // u: which room, and how far on to the next. goal: the pointer, or null.
    step(dt, u, goal) {
      time += dt
      since += dt
      entered += dt
      bumped -= dt
      fright = max(0, fright - dt * .4)
      const { w, h, f, size } = world, i = down(u + .5), on = abs(u - i) < .22
      if (on && active !== i) { active = i; entered = 0; all[i].was = 0; if (does !== HELD) does = FOLLOWS; all[i].enter() } else if (!on) active = -1
      const r = active >= 0 ? all[active] : null
      // Whoever takes over starts with a clean sheet.
      if (goal && idle > .5) r?.taken?.()
      idle = goal ? 0 : idle + dt
      eye = [eye[2] > 1 ? eye[0] + (w / 2 + ((goal ? goal[0] / w : .5) - .5) * w * .06 - eye[0]) * near(dt, 3) : w / 2, f * .5, f * 1.5]
      const deep = (x, y, z) => { const k = 1 - z / eye[2]; return [eye[0] + (x - eye[0]) * k, eye[1] + (y - eye[1]) * k, z] }
      let to = goal
      if (!goal || (idle > 0)) {
        // It shows what it can do, until somebody takes over.
        const lead = r && entered > .3 ? r.script : null
        to = [w * (.5 + .16 * sin(time * .7)), f * (.36 + .06 * sin(time * 1.1))]
        if (lead) {
          const t = (entered - .3) % r.loop, before = r.was ?? 0
          for (const [at, x, y, act] of lead) if (t >= at) {
            const [sx, sy] = r.find && act ? r.find(x) : [x, y]
            to = [sx * w, sy * f]
            if (act && (before < at || before > t)) { if (idle > 1.2 || entered < 3) this.dart(to[0], to[1]) } else if (act && t > at + .5 && !r.still?.()) to = [w * .5 + (to[0] - w * .5) * .6, f * .3]
          }
          r.was = t
        }
      }
      // Between two rooms it comes out in front of the wall.
      const z = r ? -f * .16 : f * .2, parts = 3, d = dt / parts
      for (let s = 0; s < parts; s++) {
        if (does === FOLLOWS || does === HELD) {
          const p_ = deep(...to, does === HELD ? z : z + f * .04), k = does === HELD ? 700 : goal ? 130 : 26, c = does === HELD ? 46 : goal ? 18 : 8
          p_[1] = min(p_[1], f - size * .45)
          for (let a = 0; a < 3; a++) { head.v[a] += ((p_[a] - head.at[a]) * k - head.v[a] * c) * d; head.at[a] += head.v[a] * d }
        } else if (does === DARTS) {
          if (r?.still?.()) { head.v = head.v.map((v) => v * exp(-d * 9)) } else {
            // It draws back towards whoever looks, and slams.
            const p_ = deep(...aim, since < .13 ? f * .32 : -f * .34), far = p_.map((v, a) => v - head.at[a]), l = hypot(...far) || 1, fast = f * (since < .13 ? 3 : 4.4)
            for (let a = 0; a < 3; a++) head.v[a] += (far[a] / l * fast - head.v[a]) * near(d, 40)
          }
          for (let a = 0; a < 3; a++) head.at[a] += head.v[a] * d
          if (since > (r?.still?.() ? .4 : .6) || (since > .16 && head.at[2] < -f * .32)) { does = FOLLOWS; since = 0; head.v = head.v.map((v) => v * .2) }
        } else {
          head.v[1] += f * 3.2 * d
          for (let a = 0; a < 3; a++) head.at[a] += head.v[a] * d
          const R = size * .42
          if (head.at[1] > f - R) { head.at[1] = f - R; head.v[1] *= head.v[1] > f * .5 ? -.5 : 0; head.v[0] *= .92; head.w[2] = head.v[0] / R }
          if (head.at[0] < R || head.at[0] > w - R) { head.at[0] = max(R, min(w - R, head.at[0])); head.v[0] *= -.6 }
          if (head.at[1] < R * .5) { head.at[1] = R * .5; head.v[1] = abs(head.v[1]) * .4 }
          head.v[2] += (z - head.at[2]) * 14 * d - head.v[2] * 3 * d
          const a = hypot(...head.w)
          if (a > .001) head.q = qmul(around(...head.w.map((v) => v / a), a * d), head.q)
          if (since > 1.05) { does = FOLLOWS; since = 0 }
        }
      }
      if (does !== FLIES) {
        const yaw = limit(head.v[0] / f * .5 - (to[0] / w - .5) * .6, .8), roll = limit(head.v[0] / f * .2, .6) + sin(time * 1.1) * .05
        head.q = toward(head.q, qmul(around(0, 0, 1, roll), qmul(around(0, 1, 0, yaw), around(1, 0, 0, limit(-head.v[1] / f * .35, .5)))), near(dt, 10))
      }
      r?.step(dt)
      // His body runs after it through every room.
      const want = max(w * .1, min(w * .92, head.at[0] + (body.x > head.at[0] ? 1 : -1) * f * .55))
      body.v += (limit((want - body.x) / (f * .4), 1) * f * .75 - body.v) * near(dt, 3.5)
      body.x += body.v * dt
    },
    lines: () => (active >= 0 ? all[active].lines() : []), get active() { return active }, get held() { return does === HELD },
    // Where room i stands when u is seen
    at(i, u) {
      const a = min(4, max(0, down(u))), k = smooth(0, 1, u - a), [x0, y0] = PLACE[a], [x1, y1] = PLACE[a + 1] ?? PLACE[a]
      return [(PLACE[i][0] - mix(x0, x1, k)) * world.w * 1.055, (PLACE[i][1] - mix(y0, y1, k)) * world.h]
    },
    show(u, { cell, front, split }) {
      const { w, h, f, size } = world, things = []
      let glow = 0
      for (const [i, r] of all.entries()) {
        const [x, y] = this.at(i, u)
        if (abs(x) > w * 1.05 || abs(y) > h * 1.02) continue
        const own = [...shell[r.deep ? 1 : 0]]
        // Stone between the rooms, and the dark that the words stand on
        own.push(box(-w * .056, -f * .06, -2, 0, h, 1), box(w, -f * .06, -2, w * 1.056, h, 1), box(-w * .056, f, -2, w * 1.056, h * 1.01, 1), box(-w * .056, -h * .02, -f * 2, w * 1.056, 0, 1))
        r.draw(own)
        glow = max(glow, r.fog?.() ?? 0)
        for (const t of own) { const m = new Float32Array(t.model ?? place3(0, 0, 0)); m[12] += x; m[13] += y; things.push({ ...t, model: m }) }
      }
      const r = active >= 0 ? all[active] : null, tall = f * .72, bz = r?.deep ? -f * .3 : -f * .72, s = tall, reach = (side) => {
        const from = [body.x + side * s * .165, f - s * .8, bz], d = [head.at[0] + side * size * .3 - from[0], head.at[1] - from[1], head.at[2] - from[2]], l = hypot(...d)
        return from.map((v, a) => v + d[a] / l * min(l - size * 1.05, s * (.52 + .05 * sin(time * 5 + side))))
      }
      if (!r?.deep) kit.vampire(things, { at: [body.x, f, bz], tall, sway: limit(-body.v / f * .3, .35), lean: limit(body.v / f * .2, .3), grip: .2 + .3 * sin(time * 6), hands: [reach(-1), reach(1)] }, time)
      kit.head(things, head.q, head.at, size * (r?.swell?.() ?? 1), r?.shut?.())
      for (let i = 0; i < 3; i++) { const a = time * (.6 + i * .13) + i * 2.1; kit.bat(things, w * (.5 + .4 * cos(a)), f * (.14 + .05 * i) + sin(a * 1.6) * f * .07 - fright * f * .2, -f * (.6 + .12 * i), f * .04, sin(time * (14 + i)) * .9) }
      p.paint(things, { wide: w, high: h, cell, eye, lamp: head.at, far: f * 9, time, fog: [mix(.32, .8, glow), 2.4], reach: f * mix(1.05, 1.9, glow), front, split })
    },
  }
}
