// The features: six rooms of the castle, each with a bug that everyone knows and the feature that beats it. The head does the work: it
// follows the pointer, and a click makes it slam. Whoever only scrolls sees it work by itself.
import { GLYPHS } from './glyphs.js'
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
  // The size of a room, its floor, and the size of the head
  const world = { w: 1, h: 1, f: 1, small: false, size: 1 }
  const head = { at: [0, 0, 0], v: [0, 0, 0], w: [0, 0, 0], q: [0, 0, 0, 1] }, body = { x: 0, v: 0 }
  let does = FOLLOWS, since = 0, shell = [], active = -1, idle = 9, time = 0, aim = [0, 0], bumped = 0, fright = 0, ready = false, spent = false, eye = [0, 0, 1], late = 0, after = 0, shake = 0, own = false, level = 0
  // What has happened since pictures.js last asked
  let news = []
  const glass_ = (x, y, z) => { const k = 1 - z / eye[2]; return [eye[0] + (x - eye[0]) / k, eye[1] + (y - eye[1]) / k] }
  const tell = (what) => { news.push(what); shake = max(shake, { hit: .5, break: 1, win: 1, clang: .8, miss: .15 }[what] ?? .3) }
  // Drops and splinters
  let sparks = []
  const spray = (x, y, z, many, look, much = 1) => { for (let i = 0; i < many && sparks.length < 90; i++) { const a = random() * PI * 2, v = world.f * (.4 + random()) * much; sparks.push({ at: [x, y, z], v: [cos(a) * v, sin(a) * v - world.f * .5 * much, world.f * (.2 + random() * .9) * much], s: world.f * (.006 + .014 * random()), a: random() * 6, look }) } }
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
  // Words in stone letters, centred at the origin of m
  const letters = new Map(), glyph = (c) => { if (!letters.has(c)) letters.set(c, p.mesh(new Mesh().slab(GLYPHS[c], .001, -1, .20))); return letters.get(c) }
  const long = (text) => [...text].reduce((a, c) => a + (GLYPHS[c]?.[0] ?? 220), 0) * .001
  const word = (things, m, text, em, look) => { let x = -long(text) * em / 2; for (const c of text) { if (GLYPHS[c]) things.push({ mesh: glyph(c), model: times(m, place3(x, em * .36, 0, em)), dim: false, ...look }); x += (GLYPHS[c]?.[0] ?? 220) * .001 * em } }
  // Does the head strike this? Once for each blow; it bounces off.
  const strikes = (x, y, w, h, z) => {
    const r = world.size * .42, dx = max(0, abs(head.at[0] - x) - w / 2), dy = max(0, abs(head.at[1] - y) - h / 2)
    if (bumped > 0 || (does === DARTS && since < .1) || (does === HELD && since < .3) || hypot(dx, dy) > r || abs(head.at[2] - z) > world.size * .9 || hypot(...head.v) < world.f * .8 || does === FOLLOWS || spent) return false
    bumped = .24
    fright = min(1, fright + .3)
    if (does !== HELD) { does = FLIES; since = .72; spent = true; head.v = [head.v[0] * -.25, -world.f * .7, world.f * .5]; head.w = [3, 2, -sign(head.v[0]) * 5] }
    return true
  }
  const deep_ = (x, y, z) => { const k = 1 - z / eye[2]; return [eye[0] + (x - eye[0]) * k, eye[1] + (y - eye[1]) * k, z] }
  const nearby = (x, y, far = 1) => hypot(head.at[0] - x, head.at[1] - y) < world.size * far

  // 1. "the save button does nothing." Something clear lies over it: struck, it shows; struck again, it breaks. Then the button works.
  const cause = () => {
    const press = new Spring(0, 300, 14), knock = new Spring(0, 220, 8)
    let g, sheets = [], state, t, z, won, sway, side = 0
    const front = () => sheets.find((s) => s.state < 2)
    return {
      art: 'cause',
      build() {
        const { w, f, small } = world, pw = small ? w * .84 : min(w * .5, f * 1.0), ph = small ? f * .5 : f * .66, y = f * (small ? .60 : .56)
        z = -f * .30
        g = { x: w / 2, y, w: pw, h: ph, by: y + ph * .22, bw: pw * .5, bh: ph * .24 }
        this.enter(0)
      },
      enter(level) {
        state = 0; t = 0; won = false; side = 0; press.at = press.v = 0
        sway = min(level, 3) * .06
        const [nx, ny] = world.small ? [4, 4] : [6, 4], [sx, sy] = [g.w * 1.06 / nx, g.h * 1.1 / ny], f = world.f
        sheets = Array.from({ length: 1 + min(2, level) }, (_, n) => {
          const s = { state: 0, z: z + f * (.13 - n * .035), at: 0, ...heap() }
          for (let i = 0; i < nx; i++) for (let j = 0; j < ny; j++) s.add(g.x + (i + .5 - nx / 2) * sx, g.y + (j + .5 - ny / 2) * sy, s.z, sx * .985, sy * .985, f * .018, { row: j })
          return s
        })
      },
      step(dt) {
        t += dt
        press.step(0, dt); knock.step(0, dt)
        side = won ? side * exp(-dt * 4) : sin(t * 1.5) * sway * world.w
        const s = front()
        if (s && t > .1 && strikes(g.x + side, g.y, g.w, g.h, s.z)) {
          knock.v = 9
          s.state++
          if (s.state === 2) {
            for (const l of s.env.pieces) l.at[0] += side
            s.burst(head.at[0], head.at[1], world.f * 1.9)
            for (const l of s.env.pieces) l.v[2] += world.f * random() * 1.6
            spray(head.at[0], head.at[1], s.z, 26, lit(3), 1.6)
            tell('break')
          } else { spray(head.at[0], head.at[1], s.z, 8, lit(3), .7); tell('hit') }
          t = max(t, .2)
        } else if (!s && !won && strikes(g.x + side, g.by, g.bw, g.bh, z)) { press.v = 16; won = true; t = 0; spray(g.x + side, g.by, z + world.f * .1, 34, lit(2), 1.5) }
        for (const q of sheets) if (q.state === 2) q.step(dt, false)
      },
      pilot: () => [g.x + side, g.by, t > .3],
      get won() { return won },
      line: () => (won ? 'click button "Save"' : front()?.state === 0 && front() === sheets[0] ? '' : 'covered: #save is under div.modal, component Modal (src/Modal.tsx:14)'),
      draw(things) {
        const { f } = world, k = knock.at * f * .02, dip = press.at * f * .025, x = g.x + side, bright = won ? 3 : 2.4
        things.push(slab(x, g.y, z - f * .03 + k * .4, g.w, g.h, f * .05, lit(bright)), slab(x, g.y - g.h * .43, z + k * .4, g.w * .94, g.h * .06, f * .02, lit(0)))
        for (let i = 0; i < 3; i++) things.push(slab(x, g.y - g.h * (.28 - i * .10), z, g.w * (.84 - (i * 7 % 3) * .13), g.h * .045, f * .012, lit(i === 1 ? 2 : 0)))
        things.push(slab(x, g.by + g.h * .02, z, g.bw * 1.06, g.bh * 1.16, f * .02, lit(0)), slab(x, g.by, z + f * .035 - dip, g.bw, g.bh, f * .07, lit(won && t < .16 ? 3 : 2)))
        word(things, place3(x, g.by, z + f * .066 - dip), won ? 'saved!' : 'save', g.bh * .74, lit(3))
        for (const s of sheets) {
          if (s.state === 0) { const e = f * .008; for (const c of [-1, 1]) things.push(slab(x + c * g.w * .53, g.y, s.z, e, g.h * 1.1, e, { ...lit(1.2), dim: false }), slab(x, g.y + c * g.h * .55, s.z, g.w * 1.06, e, e, { ...lit(1.2), dim: false })) }
          else for (const l of s.env.pieces) if (s.state === 1 || l.at[2] < f * .9) things.push(block({ ...l, at: s.state === 1 ? [l.at[0] + side, l.at[1], l.at[2] + knock.at * f * .02 * cos(l.at[0] * .02 + l.at[1] * .03)] : l.at }, { tone: [1, .35, 2.4] }))
        }
      },
    }
  }

  // 2. "looks fine on my screen." The page snaps from phone to desktop, light to dark, and in each view something comes loose. Hit it, and it's back.
  const views = () => {
    const parts = [], wide = new Spring(1, 150, 13), jump = new Spring(0, 260, 9)
    let night = 0, g, z, view = 0, t = 0, won = false, rest = 0, list = []
    const FLOW = [['bar', 1, .07], ['card', .31, .16], ['card', .31, .16], ['card', .31, .16], ['line', .92, .03], ['line', .97, .03], ['faint', .7, .045], ['table', .62, .13], ['button', .30, .09]]
    // phone?, dark?, what breaks there, what the browser says of it
    const VIEWS = [
      [1, 0, [7], 'table.orders reaches x=512 of 390. [390 px]'],
      [0, 1, [6], 'p.note 1.2, needs 4.5. [dark]'],
      [1, 1, [8, 2], 'button.buy reaches x=431 of 390. [390 px]'],
      [0, 0, [3, 1], 'low contrast: h3 2.1, needs 4.5. [light]'],
    ]
    const turn = (n) => { view = n; t = 0; rest = 0; for (const q of parts) q.bad = false; for (const i of list[n][2]) { parts[i].bad = true; parts[i].side = i % 2 ? 1 : -1 } }
    return {
      art: 'views',
      build() {
        const { w, f, small } = world
        z = -f * .30
        g = { x: w / 2, y: f * (small ? .60 : .56), most: small ? w * .80 : min(w * .66, f * 1.25), least: small ? w * .44 : f * .46, h: f * (small ? .56 : .68) }
        parts.length = 0
        for (const [kind, share, high] of FLOW) parts.push({ kind, share, high, bad: false, x: new Spring(g.x, 190, 11), y: new Spring(g.y, 190, 11), w: new Spring(10, 190, 13), h: new Spring(10, 190, 13), out: new Spring(0, 120, 8), pop: new Spring(0, 200, 8) })
        wide.at = g.most
        this.enter(0)
      },
      enter(level) {
        won = false; night = 0
        list = VIEWS.map(([a, b, c, d]) => [a, b, level ? [...new Set([...c, (level + a + b * 2) % 3 + 1, 8])].slice(0, 2 + (level > 1)) : c, d])
        turn(0)
      },
      step(dt) {
        t += dt
        const [phone, dark] = list[view]
        const w = wide.step(won ? g.most * (.75 + .25 * sin(t * 5)) : phone ? g.least : g.most, dt), pad = g.most * .025, left = g.x - w / 2 + pad, room = w - pad * 2
        night += ((won ? sin(t * 5) > 0 : dark) - night) * near(dt, 12)
        jump.step(0, dt)
        let x = 0, y = g.y - g.h / 2 + pad, row = 0
        for (const [i, q] of parts.entries()) {
          const full = g.most - pad * 2, cols = room > full * .62 ? 3 : 1, need = q.kind === 'card' ? (cols === 3 ? (room - pad * 2) / 3 : room) : q.kind === 'button' ? full * q.share : room * (q.kind === 'table' ? .97 : q.share), high = q.high * g.h * (q.kind === 'card' && cols === 1 ? .62 : 1)
          if (x && x + need > room + 1) { x = 0; y += row + pad; row = 0 }
          q.x.step(left + x + need / 2, dt); q.y.step(y + high / 2 - (won ? abs(sin(t * 7 + i)) * g.h * .03 : 0), dt); q.w.step(need, dt); q.h.step(high, dt)
          q.out.step(q.bad && t > .12 ? 1 : 0, dt); q.pop.step(0, dt)
          row = max(row, high)
          if (q.kind === 'card') x += need + pad; else { x = 0; y += row + pad; row = 0 }
          const s = this.spot(q)
          if (q.bad && t > .3 && !won && strikes(s[0], s[1], max(q.w.at, world.size * .7), max(q.h.at * 1.5, world.size * .4), z + world.f * .05)) { q.bad = false; q.pop.v = 14; jump.v = 6; tell('hit'); spray(head.at[0], head.at[1], z + world.f * .1, 16, lit(2)) }
        }
        if (!won && !parts.some((q) => q.bad) && (rest += dt) > .28) { if (view === list.length - 1) { won = true; t = 0; spray(g.x, g.y, z + world.f * .1, 30, lit(3), 1.6) } else turn(view + 1) }
      },
      // Where a loose part hangs
      spot: (q) => [q.x.at + q.side * q.out.at * (q.kind === 'table' || q.kind === 'button' ? wide.at * .34 : q.kind === 'faint' ? 0 : wide.at * .13), q.y.at + q.out.at * (q.kind === 'card' ? q.h.at * .55 : 0)],
      pilot() { const q = parts.find((o) => o.bad); return q && t > .3 ? [...this.spot(q), t > .4] : [g.x, g.y, false] },
      get won() { return won },
      line: () => (won ? 'no problems at 390 and 1280 px, light and dark' : list[view]?.[3] ?? ''),
      draw(things) {
        const { f } = world, w = wide.at, black = night > .5, ink = black ? 3 : 0, post = f * .03, hi = g.h * 1.06
        things.push(slab(g.x, g.y, z - f * .03, w, g.h * 1.03, f * .03, black ? { tone: [.35, 0, .9] } : lit(mix(3, 0, night))))
        for (const s of [-1, 1]) things.push(slab(g.x + s * (w / 2 + post / 2), g.y, z, post, hi, f * .1, { tone: [1.2, .3, 2.6] }), slab(g.x, g.y + s * hi / 2, z, w + post * 2, post * .7, f * .07, { tone: [1.1, .2, 2.4] }))
        for (const [i, q] of parts.entries()) {
          const [x, y] = q.side ? this.spot(q) : [q.x.at, q.y.at], o = q.out.at, wob = q.bad ? sin(time * 34 + i) * .05 : 0
          if (y > g.y + g.h * .56 && !q.bad) continue
          const look = q.bad ? (q.kind === 'faint' && sin(time * 22) > .2 ? lit(1) : lit(2)) : q.kind === 'button' || (q.kind === 'table' && 0) ? lit(2) : lit(ink)
          const m = times(spun(around(0, 0, 1, o * (q.side ?? 0) * (q.kind === 'faint' ? 0 : .16) + wob * o), x, y, z + f * (.012 + .07 * max(0, o))), scaled(max(2, q.w.at) * (1 + q.pop.at * .04 + o * .06), max(2, q.h.at) * (1 + q.pop.at * .1 + o * .3), f * .03))
          things.push({ mesh: cube, model: m, ...look })
          const on = (a, b, c, d, l) => things.push({ mesh: cube, model: times(m, times(place3(a, b, .6), scaled(c, d, .4))), ...l })
          if (q.kind === 'card') { on(0, -.16, .8, .36, q.bad ? lit(3) : lit(2)); on(-.12, .28, .55, .1, q.bad || black ? lit(0) : lit(3)) }
          if (q.kind === 'table') for (const r of [-1, 0, 1]) on(0, r * .28, .92, .1, q.bad ? lit(3) : lit(black ? 0 : 3))
          if (q.kind === 'button') on(0, 0, .5, .2, lit(3))
        }
      },
    }
  }

  // 3. "saving fails, sometimes." Calls fly to the server and back as bats, and one comes back wrong. The head eats it, the server falls, and
  // the head spits the same failure at the page until the page can take it.
  const calls = () => {
    const rack = heap(), jolt = new Spring(0, 260, 7), gulp = new Spring(0, 300, 9)
    let bats = [], state = 0, t = 0, next = 0, count = 0, g, z, spat = [], crack = 0, won = false, hits = 0, needs = 3, move = 0, y = 0
    return {
      art: 'calls',
      build() {
        const { w, f, small } = world
        z = -f * .30
        g = { ax: w * (small ? .24 : .20), sx: w * (small ? .82 : .83), y: f * (small ? .60 : .54), w: small ? w * .36 : min(w * .26, f * .48), h: f * (small ? .3 : .46) }
        rack.env.pieces.length = 0
        const n = 6, sh = f * .095, sw = small ? w * .24 : f * .32
        for (let i = 0; i < n; i++) rack.add(g.sx, f - sh * (n - i - .5), z - f * .02, sw, sh * .92, f * .24, { row: i })
        this.enter(0)
      },
      enter(level) {
        bats = []; state = 0; t = 0; next = .1; count = 0; spat = []; crack = 0; won = false; hits = 0; needs = 3 + min(level, 2); move = level ? .10 + .03 * min(level, 3) : .05; y = g.y
        for (const l of rack.env.pieces) Object.assign(l, { loose: 0, at: [...l.home], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0] })
      },
      step(dt) {
        t += dt
        jolt.step(0, dt); gulp.step(0, dt)
        crack = max(0, crack - dt * 1.6)
        const f = world.f, from = [g.ax + g.w * .5, y], to = [g.sx - f * .12, f * .62], high = f * .34
        y = g.y + (state === 2 && !won ? sin(t * 2.4) * move * f : 0)
        if (state === 0 && (next -= dt) < 0) { next = .5; count++; bats.push({ t: 0, bad: count % 3 === 1, id: count }) }
        for (const b of bats) {
          b.t += dt / .85
          const out = b.t < 1, k = out ? b.t : 2 - b.t, up = sin(k * PI) * high * (out ? 1 : .35)
          b.x = mix(from[0], to[0], k); b.y = mix(from[1], to[1], k) - up; b.home = !out
          if (state === 0 && b.bad && b.home && nearby(b.x, b.y, .8)) {
            state = 1; t = 0; gulp.v = 22; bats = bats.filter((o) => o !== b)
            tell('hit'); spray(b.x, b.y, z + f * .1, 14, lit(3))
            break
          }
        }
        bats = bats.filter((b) => { if (b.t > 1.97 && b.bad) { jolt.v = 8; crack = 1; tell('fail') } return b.t < 1.97 })
        if (state === 1 && t > .45) { state = 2; t = 0; tell('break'); for (const l of rack.env.pieces) { rack.loosen(l); l.v = [(random() - .7) * f * 1.1, -f * (.5 + random()), random() * f * 1.4]; l.w = [random() * 8 - 4, random() * 8 - 4, random() * 9] } }
        for (const b of spat) {
          b.t += dt / .26
          if (b.t >= 1 && !b.hit) {
            b.hit = true
            if (abs(b.y1 - y) < g.h * .62 && abs(b.x1 - g.ax) < g.w * .9) { jolt.v = 13; crack = 1; hits++; tell('hit'); spray(b.x1, b.y1, z + f * .08, 16, lit(3)); if (hits >= needs) { won = true; t = 0; spray(g.ax, y, z + f * .1, 30, lit(2), 1.5) } } else tell('miss')
          }
        }
        spat = spat.filter((b) => b.t < 1)
        rack.step(dt, false)
      },
      // While it spits, the head stays on its side, and a click is a shot.
      dock: (to) => (state === 2 ? [world.w * (world.small ? .74 : .62), mix(world.f * .5, to[1], .35)] : null),
      shoot(x, y1) { if (state !== 2 || won) return; gulp.v = 14; const px = x ?? g.ax; spat.push({ t: 0, x0: head.at[0] - world.size * .3, y0: head.at[1] + world.size * .1, x1: min(px, g.ax + g.w * .3), y1 }); tell('spit') },
      pilot() {
        if (state === 2) return [g.ax, g.y + sin((t + .3) * 2.4) * move * world.f, true]
        const b = bats.filter((o) => o.bad).sort((a, c) => c.t - a.t)[0]
        return b && b.t > .55 ? [b.t > 1 ? b.x : mix(g.sx, g.ax, .25), b.t > 1 ? b.y : world.f * .45, false] : [world.w * .55, world.f * .35, false]
      },
      get won() { return won },
      line: () => (won ? 'mock { "keep": 4 }' : state ? '#4 POST /api/orders: 500, after click "Save"' : ''),
      draw(things) {
        const { f } = world, k = jolt.at * f * .02, bend = around(0, 0, 1, jolt.at * .05), base = spun(bend, g.ax - k, y, z), m = (a, b, d, w, h, deep_, look) => ({ mesh: cube, model: times(times(base, place3(a, b, d)), scaled(w, h, deep_)), ...look }), broke = crack > .55
        things.push(m(0, 0, -f * .02, g.w, g.h, f * .05, lit(broke ? 2 : 3)), m(0, -g.h * .43, f * .008, g.w * .94, g.h * .07, f * .02, lit(0)))
        if (broke && !won) word(things, times(base, place3(0, -g.h * .06, f * .03)), '500', g.h * .5, lit(3))
        else if (won) word(things, times(base, place3(0, -g.h * .06, f * .03)), 'ok!', g.h * .5, lit(2))
        else for (let i = 0; i < 4; i++) things.push(m(-g.w * .08, -g.h * (.27 - i * .12), f * .008, g.w * (.7 - (i * 5 % 3) * .1), g.h * .05, f * .012, lit(i === 2 ? 2 : 0)))
        things.push(m(0, g.h * .33, f * .02, g.w * .7, g.h * .2, f * .05, lit(broke ? 0 : 2)))
        word(things, times(base, place3(0, g.h * .33, f * .05)), 'save', g.h * .16, lit(3))
        for (const l of rack.env.pieces) {
          if (l.at[2] > f * .9) continue
          things.push(block(l, { tone: [1.1, .15, 2.3] }))
          for (const i of [0, 1, 2]) things.push({ mesh: cube, model: times(times(spun(l.q, ...l.at), place3(l.half[0] * (-.7 + i * .28), 0, l.half[2])), scaled(l.half[0] * .16, l.half[1] * .5, f * .01)), ...lit(state < 2 && sin(time * (5 + i * 3) + l.row * 2 + i) > -.2 ? (i ? 3 : 2) : 0) })
        }
        const fly = (x, y_, bad, seed, big) => kit.bat(things, x, y_, z + f * .1, f * big, sin(time * 21 + seed) * .9, bad ? lit(sin(time * 30) > 0 ? 2 : 3) : { tone: [.3, .3, 1] })
        for (const b of bats) fly(b.x, b.y, b.bad && b.home, b.id, b.bad && b.home ? .15 : .06)
        for (const b of spat) fly(mix(b.x0, b.x1, b.t), mix(b.y0, b.y1, b.t) - sin(b.t * PI) * f * .04, true, b.t, .13)
      },
      swell: () => 1 + max(-.3, gulp.at * .05) + (state && !won ? .10 : 0),
    }
  }

  // 4. "every click lags." The whole room does, until the red blocks are out.
  const slow = () => {
    const tower = heap(), swing = { a: .5, v: 0 }
    let state = 0, t = 0, beat = 0, reds = [], z, pulse = 0, won = false, clock = 0
    return {
      art: 'slow',
      build() {
        const { w, f, small } = world, bw = small ? w * .20 : f * .21, bh = small ? f * .105 : f * .118, x = w * (small ? .58 : .60), rows = 6
        z = -f * .30
        tower.env.pieces.length = 0
        for (let j = 0; j < rows; j++) for (let i = 0; i < 3; i++) tower.add(x + (i - 1 + (j % 2 ? .12 : -.12)) * bw * 1.01, f - (j + .5) * bh * 1.01, z, bw * .97, bh * .97, f * .2, { row: rows - j, n: j * 3 + i })
        this.enter(0)
      },
      enter(level) {
        state = 0; t = 0; beat = 0; won = false; swing.a = .5; swing.v = 0
        reds = [[4, 12, 8], [4, 15, 2, 10], [6, 14, 4, 11, 0]][min(level, 2)]
        for (const l of tower.env.pieces) Object.assign(l, { loose: 0, gone: false, at: [...l.home], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0], from: undefined, age: 0, falls: undefined })
      },
      red: () => tower.env.pieces.find((l) => l.n === reds[state] && !l.gone),
      step(dt) {
        t += dt
        if ((beat += dt) > .4 && !won) { beat = 0; pulse = 1 }
        pulse *= exp(-dt * 6)
        const r = this.red()
        if (r && !r.loose && !won && t > .15 && strikes(r.at[0], r.at[1], r.half[0] * 1.7, r.half[1] * 1.5, z + r.half[2])) {
          state++; t = 0
          tower.loosen(r); r.v = [sign(head.v[0] || 1) * world.f * (1 + random()), -world.f * 1.6, world.f * 1.5]; r.w = [4, 6, 8]; r.out = true
          for (const l of tower.env.pieces) if (!l.loose && l.row < r.row) { l.falls = .03 + (7 - l.row) * .03 + random() * .08 }
          tell(state === reds.length ? 'break' : 'hit'); spray(...r.at, 20, lit(2), 1.3)
          if (state === reds.length) won = true
        }
        tower.step(dt, false)
        // What fell stands up again without it.
        if (t > .42) for (const l of tower.env.pieces) if (l.loose === 1 && !l.gone) { if (reds.slice(0, state).includes(l.n)) { if (t > .9) l.gone = true } else { l.loose = 2; l.age = 0; l.from = undefined } }
        const drag = won ? 1.3 : .3
        swing.v += -swing.a * 30 * drag * drag * dt
        swing.a += swing.v * dt
        const e = swing.a ** 2 + (swing.v / (5.5 * drag)) ** 2, fix = 1 + (.25 - e) * dt
        swing.a *= fix; swing.v *= fix
        clock += (won ? 14 : .5) * dt
      },
      pilot() { const r = this.red(); return r && !won ? [r.home[0], r.home[1], t > (state ? .75 : .35) && !r.loose] : [world.w * .4, world.f * .35, false] },
      get won() { return won },
      // How many pictures a second this room gets
      lag: () => (won ? 0 : [7, 11, 16, 22, 30][state]),
      line: () => (won ? "memo can't skip it, because onPick is new each time" : 'Row src/Table.tsx:9 200 times'),
      draw(things) {
        const { w, f, small } = world, x = w * (small ? .15 : .20), y = f * .30, cw = small ? w * .22 : f * .30, r = this.red()
        things.push(slab(x, f * .58, z - f * .2, cw, f * .84, f * .16, { tone: [.9, .1, 1.8] }), slab(x, f * .66, z - f * .115, cw * .66, f * .56, f * .01, { tone: BLACK }))
        const face = min(f * .11, w * .1), rod = around(0, 0, 1, swing.a * (small ? .5 : 1)), end = [x - sin(swing.a * (small ? .5 : 1)) * f * .36, y + f * .08 + cos(swing.a) * f * .36, z - f * .10], hand = (a, l) => things.push({ mesh: cube, model: times(spun(around(0, 0, 1, a), x, y, z - f * .08), new Float32Array([f * .01, 0, 0, 0, 0, l, 0, 0, 0, 0, f * .01, 0, 0, -l / 2, 0, 1])), ...lit(0) })
        things.push({ mesh: disc, model: times(spun(around(1, 0, 0, PI / 2), x, y, z - f * .11), scaled(face, f * .04, face)), ...lit(3) }, { mesh: cone, model: limb([x, y + f * .08, z - f * .10], end, f * .006), ...lit(3) }, { mesh: disc, model: times(times(spun(rod, ...end), spun(around(1, 0, 0, PI / 2), 0, 0, 0)), scaled(f * .05, f * .02, f * .05)), ...lit(2) })
        hand(clock, face * .8); hand(clock / 12, face * .5)
        for (const l of tower.env.pieces) {
          if (l.gone || l.at[2] > f * .9) continue
          const red = l === r || (l.loose && reds.slice(0, state).includes(l.n)), s = 1 + (l.loose ? 0 : pulse * (red ? .16 : .05))
          things.push(block({ ...l, half: l.half.map((v) => v * s) }, red ? lit(2) : { tone: [1.1, .25 + (won ? .5 : pulse * (l.loose ? 0 : 1.2)), 2.6] }))
          things.push({ mesh: cube, model: times(times(spun(l.q, ...l.at), place3(0, 0, l.half[2])), scaled(l.half[0] * 1.1 * s, l.half[1] * .24, f * .01)), ...lit(red ? 3 : pulse > .4 && !l.loose && !won ? 3 : 0) })
        }
      },
    }
  }

  // 5. "it broke again." Shut what has come open. It opens again, and more with it, but ghosts of the head repeat every move it has made.
  const test = () => {
    let g = [], z, wave = 0, t = 0, won = false, waves = [], ghosts = [], breath = 0, laps = 0
    const ORDERS = [[1, 3, 5, 0, 2, 4], [4, 0, 2, 3, 5, 1], [0, 5, 1, 4, 3, 2]]
    let order = ORDERS[0]
    // Everything up to this wave stands open, and the ghosts start over.
    const open = (n) => {
      wave = n; t = 0; breath = 0
      ghosts = waves.slice(0, n).map((moves, i) => ({ moves, i, done: 0, at: [world.w * .5, world.f * .1] }))
      for (const i of order.slice(0, n * 2 + 2)) if (g[i].shut) { g[i].shut = false; g[i].lid.v = 6 }
      waves[n] = []
    }
    const shut = (i, side) => { const o = g[i]; if (o.shut) return false; o.shut = true; o.lid.v = -22; o.spark = 1; o.kick.v = sign(side || 1) * 4; return true }
    return {
      art: 'test',
      build() {
        const { w, f, small } = world, s = small ? min(w * .25, f * .23) : f * .27
        z = -f * .34
        g = Array.from({ length: 6 }, (_, i) => ({ x: w / 2 + (i % 3 - 1) * (small ? w * .29 : min(w * .25, f * .48)), y: f * (i < 3 ? .40 : .77), s, lid: new Spring(0, 150, 9), kick: new Spring(0, 220, 7), shut: true, spark: 0 }))
        this.enter(0)
      },
      enter(level) { won = false; waves = []; laps = 0; order = ORDERS[level % 3]; for (const o of g) Object.assign(o, { shut: true, spark: 0 }); open(0) },
      step(dt) {
        t += dt
        for (const [i, o] of g.entries()) {
          o.lid.step(o.shut ? 0 : 1, dt); o.kick.step(0, dt); o.spark *= exp(-dt * 5)
          if (o.lid.at < 0) { o.lid.at = 0; o.lid.v *= -.3 }
          if (!won && t > .12 && !o.shut && strikes(o.x, o.y, o.s * .8, o.s * 1.1, z)) { shut(i, head.v[0]); waves[wave].push({ i, at: t }); tell('hit'); spray(o.x, o.y, z + world.f * .1, 14, lit(2)) }
        }
        for (const [k, a] of ghosts.entries()) {
          const d = a.moves[a.done]
          if (!d) { a.at = [mix(a.at[0], world.w * (.42 + .16 * k), near(dt, 3)), mix(a.at[1], world.f * (.14 + .03 * sin(time * 3 + k)), near(dt, 3))]; continue }
          const from = a.moves[a.done - 1], start = from ? min(from.at, d.at - .2) : d.at - .5, o = g[d.i], e = max(0, min(1, (t - start) / (d.at - start))), p0 = a.from ?? (a.from = [...a.at])
          a.at = [mix(p0[0], o.x, e * e), mix(p0[1], o.y, e * e) - sin(e * PI) * world.f * .1]
          if (e >= 1) { a.done++; a.from = null; if (shut(d.i, o.x - p0[0])) { tell('ghost'); spray(o.x, o.y, z + world.f * .1, 8, lit(3)) } }
        }
        if (g.every((o) => o.shut) && (breath += dt) > (won ? .7 : .3)) {
          if (won) { laps++; for (const m of waves) m.forEach((d, j) => { d.at = .25 + j * .22 + random() * .1 }); const keep = waves.slice(0, 3); open(2); ghosts.push({ moves: keep[2], i: 2, done: 0, at: [head.at[0], head.at[1]] }); waves = keep } else if (wave < 2) { for (const d of waves[wave]) d.at = min(d.at, 1.5 + d.at * .2); open(wave + 1); tell('open') } else { won = true; breath = 0; t = 0 }
        }
      },
      pilot() { const own = order.slice(wave * 2, wave * 2 + 2).map((i) => g[i]).find((o) => !o.shut); return own && !won ? [own.x, own.y, t > .3] : [world.w / 2, world.f * .3, false] },
      get won() { return won },
      line: () => (won ? "await page.getByRole('button', { name: 'Close' }).click()" : ''),
      draw(things) {
        const { f } = world
        for (const [i, o] of g.entries()) {
          const cw = o.s * .60, ch = o.s * 1.06, base = spun(around(0, 0, 1, o.kick.at * .05), o.x, o.y, z), m = (x, y, d, w, h, deep_, look) => ({ mesh: cube, model: times(times(base, place3(x, y, d)), scaled(w, h, deep_)), ...look }), a = min(1.25, o.lid.at)
          things.push(m(0, 0, -f * .06, cw * 1.18, ch * 1.13, f * .12, { tone: [1.1, .15, 2.4] }), m(0, 0, f * .005, cw, ch, f * .006, { tone: BLACK }))
          if (a > .15) {
            const peek = sin(time * 13 + i * 2) * cw * .04, wide = min(1, a)
            for (const s of [-1, 1]) things.push({ mesh: ball, model: times(times(base, place3(s * cw * .17 + peek, -ch * .16, f * .03)), scaled(o.s * .07 * wide, o.s * .09 * wide, o.s * .03)), ...lit(3) }, { mesh: ball, model: times(times(base, place3(s * cw * .17 + peek, -ch * .15, f * .045)), scaled(o.s * .025, o.s * .035, o.s * .03)), ...lit(2) })
            for (let k = -2; k <= 2; k++) things.push({ mesh: sharp, model: times(times(base, place3(k * cw * .13 + peek, ch * .06, f * .02)), scaled(cw * .055, ch * .13 * (1 - abs(k) * .12), cw * .05)), ...lit(3) })
          }
          const door = times(times(base, spun(around(0, 1, 0, -a * 1.9), -cw / 2, 0, f * .02)), place3(cw / 2, 0, 0)), on = (x, y, d, w, h, deep_, look) => things.push({ mesh: cube, model: times(times(door, place3(x, y, d)), scaled(w, h, deep_)), ...look })
          on(0, 0, 0, cw, ch, f * .03, lit(o.spark > .3 ? 3 : o.shut ? 1.2 : 2)); on(0, -ch * .08, f * .018, cw * .12, ch * .5, f * .008, lit(0)); on(0, -ch * .16, f * .018, cw * .5, ch * .08, f * .008, lit(0))
        }
        for (const a of ghosts) kit.ghost(things, around(0, 1, 0, sin(time * 5 + a.i) * .4), [a.at[0], a.at[1], z + f * .16], world.size * .86)
      },
    }
  }

  // 6. "stuck at the login." Take the key, shut the eyes, and fly: every gate opens for it, down to the moon.
  const login = () => {
    let state = 0, t = 0, g, z, gates = [], key = [0, 0, 0], spin = 0, won = false, run = 0, speed = 0, pace = 1, passed = 0
    const hold = () => -world.f * .16
    return {
      art: 'login', deep: true,
      build() {
        const { w, f, small } = world
        z = -f * .22
        g = { key: [w * (small ? .24 : .30), f * .5, z], half: small ? w * .46 : min(w * .36, f * .66), top: f * .08 }
        this.enter(0)
      },
      enter(level) {
        state = 0; t = 0; spin = 0; key = [...g.key]; won = false; run = 0; speed = 0; passed = 0; pace = 1 + min(level, 4) * .18
        const at = [[.25, -.15], [-.45, .15], [.45, .1], [-.1, -.3], [0, .12], [-.5, -.2], [.5, -.25]]
        gates = at.slice(0, 5 + min(2, level)).map(([a, b], i) => ({ z: -world.f * (1.0 + i * .95), x: world.w / 2 + a * g.half * 1.1, y: world.f * (.55 + b * .8), up: new Spring(0, 90, 11), open: false }))
      },
      step(dt) {
        t += dt
        spin += dt * (won ? 11 : 1.4)
        const f = world.f
        if (state === 0) {
          key = [g.key[0], g.key[1] + sin(time * 2) * f * .012, z]
          if (nearby(key[0], key[1], .8)) { state = 1; t = 0; tell('hit'); spray(...key, 14, lit(3)) }
          return
        }
        if (!won) key = [head.at[0] + world.size * .1, head.at[1] + world.size * .45, head.at[2] + world.size * .25]
        const next = gates.find((q) => !q.open), stop = next && next.z >= hold() - 1
        speed += ((stop ? 0 : won ? f * .9 : f * 2.5 * pace) - speed) * near(dt, stop ? 30 : 4)
        let go = speed * dt
        if (next) go = min(go, max(0, hold() - next.z))
        if (!won || run < 9 * f) { run += go; for (const q of gates) q.z += go }
        // Next to the lock when the gate comes: it flies open. Elsewhere it holds until the key gets there.
        if (next && next.z > hold() - f * .3) {
          if (hypot(key[0] - next.x, key[1] - next.y - world.size * .3) < world.size * .85) {
            next.open = true; passed++; next.up.v = 5
            tell(passed === gates.length ? 'break' : 'hit'); spray(next.x, next.y, next.z + f * .1, 18, lit(2), 1.2)
            if (passed === gates.length) { won = true; t = 0 }
          } else if (stop && !next.rung) { next.rung = true; tell('clang'); head.v[2] = f * 1.2 }
        }
        for (const q of gates) q.up.step(q.open ? 1 : 0, dt)
      },
      shut: () => state === 1 && !won,
      pilot() { if (state === 0) return [g.key[0], g.key[1], false]; const q = gates.find((o) => !o.open); return q ? [q.x - world.size * .1, q.y - world.size * .15, false] : [world.w * .5, world.f * .42, false] },
      get won() { return won },
      line: () => (won ? 'signed in' : state ? 'login.txt: sid (hidden), token (hidden)' : 'login.txt'),
      fog: () => (won ? smooth(0, .7, t) * smooth(6, 3, t) : 0),
      // The walls and the floor run past.
      runs: () => run % (world.f * .42),
      draw(things) {
        const { w, f, small } = world, x = w / 2, L = -f * 2.05, grow = 1 + smooth(0, 9 * f, run) * .5 + (won ? smooth(0, 2, t) * .35 : 0)
        things.push({ mesh: disc, model: times(spun(around(1, 0, 0, PI / 2), x, f * .42, L + 4), scaled(f * .5 * grow, 4, f * .5 * grow)), ...lit(3), dim: false })
        for (let i = 0; i < 6; i++) { const pz = L + ((i * f * .5 + run) % (f * 3)); for (const s of [0, 1]) things.push(box(s ? w - f * .1 : 0, 0, pz, s ? w : f * .1, f, pz + f * .1, { tone: [1.1, .1, 2.4], dim: false })) }
        for (const q of gates) {
          if (q.z < L || q.z > f * 1.1) continue
          const lift = q.up.at * f * 1.05, bars = small ? 5 : 7, r = f * .016, wall = { kind: 1, tone: [.9, .05, 2.2], brick: f * .3 }, iron = { tone: [1.2, .3, 2.6] }
          if (q.z < f * .2) things.push(box(-w * .1, 0, q.z - f * .06, x - g.half, f, q.z, wall), box(x + g.half, 0, q.z - f * .06, w * 1.1, f, q.z, wall), box(x - g.half, -f * .1, q.z - f * .07, x + g.half, g.top, q.z + f * .02, { tone: [1, .1, 2.3] }))
          if (lift > f * .95) continue
          for (let i = 0; i < bars; i++) { const bx = x + ((i + .5) / bars * 2 - 1) * g.half; things.push(box(bx - r, g.top - lift, q.z - r, bx + r, f * .95 - lift, q.z + r, iron), { mesh: sharp, model: limb([bx, f * .95 - lift, q.z], [bx, f * 1.0 - lift, q.z], r * 1.3), ...iron }) }
          for (const y of [.3, .74]) things.push(box(x - g.half, f * y - r - lift, q.z - r * 1.2, x + g.half, f * y + r - lift, q.z + r * 1.2, iron))
          const big = f * (.19 + (q.open ? 0 : .02 * sin(time * 12)))
          things.push(slab(q.x, q.y - lift, q.z + r, big, big, f * .05, lit(2)), { mesh: ring, model: times(spun([0, 0, 0, 1], q.x, q.y - lift, q.z + r + f * .03, big * .72), scaled(1, 1, .3)), ...lit(3), dim: false }, slab(q.x, q.y - lift, q.z + r + f * .027, f * .03, f * .09, f * .004, lit(0)))
        }
        const s = world.size * .34, m = times(spun(qmul(around(0, 1, 0, won ? spin : sin(spin) * .7), around(0, 0, 1, state === 0 ? .5 : 0)), ...key), place3(0, 0, 0, s))
        if (!won || t < .3) things.push({ mesh: ring, model: times(m, spun([0, 0, 0, 1], -1.0, 0, 0, .55)), ...lit(3), dim: false }, { mesh: cube, model: times(times(m, place3(.45, 0, 0)), scaled(1.9, .2, .2)), ...lit(3), dim: false }, { mesh: cube, model: times(times(m, place3(1.2, .28, 0)), scaled(.18, .5, .2)), ...lit(3), dim: false }, { mesh: cube, model: times(times(m, place3(.85, .22, 0)), scaled(.16, .36, .2)), ...lit(3), dim: false })
        if (won) for (let i = 0; i < 12; i++) { const a = i * 2.4 + time * .3, r = f * (.1 + t * (.25 + (i % 5) * .08)); kit.bat(things, x + cos(a) * r, f * .42 + sin(a) * r * .8, L + f * (.2 + t * .5 + i * .02), f * .09, sin(time * 18 + i) * .9, { tone: [.2, 0, .8] }) }
      },
    }
  }

  const all = [cause(), views(), calls(), slow(), test(), login()]
  // From room to room: right, down, left, down, right
  const PLACE = [[0, 0], [1, 0], [1, 1], [0, 1], [0, 2], [1, 2]]
  kit.ghost = (things, q, at, size) => { const own = []; kit.head(own, q, at, size); own[0].tone = [0, 0, 3]; own[1].tone = [0, 3, 3]; own[2].tone = [0, 1, 3]; things.push(...own) }
  // Beaten by a visitor, it starts over a little harder.
  const begin = (i) => { level = active === i && own ? level + 1 : 0; own = false; active = i; after = 0; if (does !== HELD) { does = FOLLOWS; since = 0 } all[i].enter(level); all[i].told = false }
  return {
    slower: p.slower, order: all.map((r) => r.art), get won() { return active >= 0 && all[active].won },
    news() { const n = news; news = []; return n },
    build(w, h, f, small) {
      Object.assign(world, { w, h, f, small, size: small ? min(w * .28, f * .22) : min(f * .25, w * .17) })
      const t = f * .1, L = -f * 1.05, D = -f * 2.05
      for (const [i, z] of [[0, L], [1, D]]) {
        const [back, sides, ribs, tiles] = [0, 0, 0, 0].map(() => new Mesh()), far = i ? f * .5 : 0
        back.box(-w * .2, -t, z - t, w * 1.2, f, z)
        for (const s of [0, 1]) sides.box(s ? w : -w * .055, -t, z - far, s ? w * 1.055 : 0, f, 0)
        tiles.box(-w * .2, f, z - far, w * 1.2, f + t, 0)
        // Beams along the ceiling, and pillars in the corners
        for (const k of [.18, .5, .82]) ribs.box(w * k - t * .22, 0, z, w * k + t * .22, t * .45, 0)
        for (const s of [0, 1]) ribs.turned([[f, t * .9], [f - t * .6, t * .9], [f - t, t * .5], [t * 1.4, t * .5], [t * .9, t * .85], [0, t * .85]], 14, () => 1, s ? w - t * .6 : t * .6, z + t * .9)
        if (!i) for (const k of [.2, .5, .8]) ribs.rib([[w * k - f * .16, f * .6, z + 2], [w * k - f * .16, f * .34, z + 2], [w * k - f * .1, f * .22, z + 2], [w * k, f * .14, z + 2], [w * k + f * .1, f * .22, z + 2], [w * k + f * .16, f * .34, z + 2], [w * k + f * .16, f * .6, z + 2]], [0, 0, 1], t * .4, t * .28)
        shell[i] = kit.room(shell[i] ?? [], [{ mesh: back, kind: 1, tone: [.9, 0, 2], brick: t * 3 }, { mesh: ribs, tone: [1, .04, 2.3] }, { mesh: sides, kind: 1, tone: [.9, 0, 2], brick: t * 3, runs: true }, { mesh: tiles, kind: 2, tone: [.85, 0, 2.6], brick: t * 2.1, runs: true }])
      }
      for (const r of all) r.build()
      if (!ready) { ready = true; head.at = [w * .5, f * .3, -f * .22]; body.x = w * .9 }
    },
    near: (x, y) => { const k = 1 - head.at[2] / eye[2]; return hypot(eye[0] + (head.at[0] - eye[0]) / k - x, eye[1] + (head.at[1] - eye[1]) / k - y) < world.size * .75 },
    hold() { if (all[active]?.dock?.([0, 0])) return; does = HELD; since = 0; spent = false; idle = 0 },
    // A short press is a click: it slams there.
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
    dart(x, y) { const r = all[active]; if (r?.dock?.([x, y])) { does = FOLLOWS; const [dx, dy] = deep_(x, y, -world.f * .3); r.shoot(dx, dy); return } aim = [x, y]; does = DARTS; since = 0; spent = false; bumped = 0 },
    // u: which room, and how far on to the next. goal: the pointer, or null.
    step(dt, u, goal) {
      const i = down(u + .5), on = abs(u - i) < .22
      if (on && active !== i) begin(i); else if (!on) active = -1
      if (goal) own = true
      // A room that lags gets fewer pictures, and what it does comes late.
      const hz = active >= 0 && abs(u - i) < .02 ? all[active].lag?.() : 0
      if (hz && dt) { late += dt; if (late < 1 / hz) return; dt = min(.2, late) }
      late = 0
      for (let left = dt; left > 1e-5; left -= 1 / 40) this.move(min(left, 1 / 40), goal)
    },
    move(dt, goal) {
      time += dt; since += dt; bumped -= dt
      fright = max(0, fright - dt * .4); shake *= exp(-dt * 7)
      const { w, h, f, size } = world, r = active >= 0 ? all[active] : null
      idle = goal ? 0 : idle + dt
      eye = [eye[2] > 1 ? eye[0] + (w / 2 + ((goal ? goal[0] / w : .5) - .5) * w * .06 - eye[0]) * near(dt, 3) : w / 2, f * .5, f * 1.5]
      let to = goal ?? [w * (.5 + .16 * sin(time * .7)), f * (.36 + .06 * sin(time * 1.1))], pilot = false
      // It shows what it can do, until somebody takes over.
      if (r && !goal) {
        const [x, y, act] = r.pilot(), docked = r.dock?.([x, y])
        to = glass_(x, y, -f * .16)
        pilot = true
        if (act && does === FOLLOWS && since > (docked ? .42 : .22) && (docked || hypot(head.at[0] - x, head.at[1] - y) < size * .45)) { if (docked) { since = 0; r.shoot(x, y) } else this.dart(...glass_(x, y, -f * .3)) }
      }
      const dock = r?.dock?.(to)
      if (dock) to = dock
      // Between two rooms it comes out in front of the wall.
      const z = r ? -f * .16 : f * .2, parts = 3, d = dt / parts
      for (let s = 0; s < parts; s++) {
        if (does === FOLLOWS || does === HELD) {
          const p_ = deep_(...to, does === HELD ? z : z + f * .04), k = does === HELD ? 700 : goal ? 240 : pilot ? 95 : 26, c = does === HELD ? 46 : goal ? 26 : pilot ? 17 : 8
          p_[1] = min(p_[1], f - size * .45)
          for (let a = 0; a < 3; a++) { head.v[a] += ((p_[a] - head.at[a]) * k - head.v[a] * c) * d; head.at[a] += head.v[a] * d }
        } else if (does === DARTS) {
          // It draws back towards whoever looks, and slams.
          const p_ = deep_(...aim, since < .1 ? f * .32 : -f * .36), far = p_.map((v, a) => v - head.at[a]), l = hypot(...far) || 1, fast = f * (since < .1 ? 3 : 5.4)
          for (let a = 0; a < 3; a++) head.v[a] += (far[a] / l * fast - head.v[a]) * near(d, 45)
          for (let a = 0; a < 3; a++) head.at[a] += head.v[a] * d
          if (since > .6 || (since > .13 && head.at[2] < -f * .34)) { does = FOLLOWS; since = 0; head.v = head.v.map((v) => v * .2); }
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
        head.q = toward(head.q, qmul(around(0, 0, 1, roll), qmul(around(0, 1, 0, dock ? -.9 : yaw), around(1, 0, 0, limit(-head.v[1] / f * .35, .5)))), near(dt, 10))
      }
      r?.step(dt)
      if (r?.won) { if (!r.told) { r.told = true; tell('win') } after += dt; if (after > 4.2) begin(active) }
      for (const s of sparks) { s.v[1] += f * 2.6 * dt; for (let a = 0; a < 3; a++) s.at[a] += s.v[a] * dt; if (s.at[1] > f - 2) { s.at[1] = f - 2; s.v = [0, 0, 0]; s.s *= exp(-dt * 3) } }
      sparks = sparks.filter((s) => s.s > f * .003 && s.at[2] < f)
      // His body runs after it through every room.
      const want = max(w * .1, min(w * .92, head.at[0] + (body.x > head.at[0] ? 1 : -1) * f * .55))
      body.v += (limit((want - body.x) / (f * .4), 1) * f * .75 - body.v) * near(dt, 3.5)
      body.x += body.v * dt
    },
    line: () => (active >= 0 ? all[active].line() : ''), get active() { return active }, get held() { return does === HELD },
    // Where room i stands on the glass
    at(i, u) {
      const a = min(4, max(0, down(u))), k = smooth(0, 1, u - a), [x0, y0] = PLACE[a], [x1, y1] = PLACE[a + 1]
      return [(PLACE[i][0] - mix(x0, x1, k)) * world.w * 1.055, (PLACE[i][1] - mix(y0, y1, k)) * world.h]
    },
    show(u, { cell, front, split, turned }) {
      const { w, h, f, size } = world, things = []
      let glow = 0
      for (const [i, r] of all.entries()) {
        const [x, y] = this.at(i, u)
        if (abs(x) > w * 1.05 || abs(y) > h * 1.02) continue
        const own = shell[r.deep ? 1 : 0].map((t) => (r.runs && t.runs ? { ...t, model: place3(0, 0, r.runs()) } : t))
        // Stone between the rooms, and the dark that the words stand on
        own.push(box(-w * .056, -f * .06, -2, 0, h, 1), box(w, -f * .06, -2, w * 1.056, h, 1), box(-w * .056, f, -2, w * 1.056, h * 1.01, 1), box(-w * .056, -h * .02, -f * 2, w * 1.056, 0, 1))
        r.draw(own)
        if (i === active) for (const s of sparks) own.push({ mesh: cube, model: times(spun(around(0, 0, 1, s.a + time * 6), ...s.at), scaled(s.s, s.s, s.s)), dim: false, ...s.look })
        glow = max(glow, r.fog?.() ?? 0)
        for (const t of own) { const m = new Float32Array(t.model ?? place3(0, 0, 0)); m[12] += x; m[13] += y; things.push({ ...t, model: m }) }
      }
      const r = active >= 0 ? all[active] : null, tall = f * .72, bz = r?.deep ? -f * .3 : -f * .72, s = tall, reach = (side) => {
        const from = [body.x + side * s * .165, f - s * .8, bz], d = [head.at[0] + side * size * .3 - from[0], head.at[1] - from[1], head.at[2] - from[2]], l = hypot(...d)
        return from.map((v, a) => v + d[a] / l * min(l - size * 1.05, s * (.52 + .05 * sin(time * 5 + side))))
      }
      if (!r?.deep) kit.vampire(things, { at: [body.x, f, bz], tall, sway: limit(-body.v / f * .3, .35), lean: limit(body.v / f * .2, .3), grip: .2 + .3 * sin(time * 6), hands: [reach(-1), reach(1)] }, time)
      kit.head(things, head.q, head.at, size * (r?.swell?.() ?? 1), r?.shut?.())
      if (!r?.deep) for (let i = 0; i < 3; i++) { const a = time * (.6 + i * .13) + i * 2.1; kit.bat(things, w * (.5 + .4 * cos(a)), f * (.14 + .05 * i) + sin(a * 1.6) * f * .07 - fright * f * .2, -f * (.6 + .12 * i), f * .04, sin(time * (14 + i)) * .9) }
      const jolt = shake > .02 ? [sin(time * 91) * shake * f * .05, cos(time * 77) * shake * f * .05] : [0, 0]
      p.paint(things, { wide: w, high: h, cell, eye: [eye[0] + jolt[0], eye[1] + jolt[1], eye[2]], lamp: head.at, far: f * 9, time, fog: [mix(.32, .8, glow), 2.4], reach: f * mix(1.05, 1.9, glow), front, split, turned: turned ? f / cell : -1 })
      return shake
    },
  }
}
