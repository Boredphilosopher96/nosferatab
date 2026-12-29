// The castle that the headline, the memory, the context and the speed are shown in. The vampire's head is its lamp.
import { GLYPHS } from './glyphs.js'
import { Mesh, arch, around, cross, dot, limb, mix, mix3, painter, place3, qmul, qnorm, smooth, spun, times } from './depth.js'

const { sin, cos, PI, min, max, hypot, abs, sqrt, exp } = Math
const limit = (v, by) => max(-by, min(by, v))
const BLACK = [0, 0, 0], CLOTH = [.4, 0, 1.2]

// The vampire without its head, one unit high, standing at the origin with y up
function dress(p) {
  const pleats = (a, y) => 1 + 0.075 * cos(a * 11) * smooth(0.75, 0.05, y), at = (y, r, a) => [sin(a) * r, y, cos(a) * r]
  const coat = new Mesh().turned([[0, .27, .21], [.08, .245, .19], [.22, .205, .16], [.4, .165, .13], [.56, .145, .11], [.68, .16, .115], [.78, .185, .115], [.85, .19, .1], [.89, .13, .08], [.92, .06, .06]], 66, pleats)
  const neck = new Mesh().turned([[.88, .05], [.95, .048], [.97, .052], [.97, .001]], 14)
  const collar = new Mesh().sheet(Array.from({ length: 7 }, (_, j) => Array.from({ length: 27 }, (_, i) => {
    const s = i / 26 * 2 - 1, a = PI + s * 2.35, t = j / 6, tip = Math.pow(abs(s), 2.2)
    return at(mix(.875, 1.0 + .16 * tip, t), mix(.10, .235 + .03 * tip, t ** 1.4), a)
  })), false)
  const cape = new Mesh().sheet(Array.from({ length: 13 }, (_, j) => Array.from({ length: 49 }, (_, i) => {
    const s = i / 48 * 2 - 1, t = j / 12, a = PI + s * mix(1.75, 1.95, t)
    return at(mix(.875, .015, t), mix(.17, .43, t ** .8) * (1 + .06 * t * cos(s * 26)), a)
  })), false)
  // Shirt, bow and buttons
  const shirt = new Mesh()
  const k = shirt.point(-.07, .875, .105, 0, .2, 1); shirt.point(.07, .875, .105, 0, .2, 1); shirt.point(0, .60, .131, 0, .2, 1); shirt.list.push(k, k + 1, k + 2)
  const bow = new Mesh()
  for (const s of [-1, 1]) { const i = bow.point(0, .872, .125, 0, 0, 1); bow.point(s * .06, .905, .118, 0, 0, 1); bow.point(s * .06, .84, .118, 0, 0, 1); bow.list.push(i, i + 1, i + 2) }
  return { coat: p.mesh(coat), neck: p.mesh(neck), collar: p.mesh(collar), cape: p.mesh(cape), shirt: p.mesh(shirt), bow: p.mesh(bow) }
}


// Everything that more than one room needs. It is null without a graphics chip.
export function tools(canvas) {
  const p = painter(canvas)
  if (!p) return null
  const turnedMesh = (rings, many, f) => p.mesh(new Mesh().turned(rings, many, f))
  const wear = dress(p), cone = turnedMesh([[0, 1], [1, .62]], 12), sharp = turnedMesh([[0, 1], [.5, .8], [1, .02]], 7), ball = turnedMesh(Array.from({ length: 9 }, (_, i) => [cos(i / 8 * PI), sin(i / 8 * PI) + .001]), 14)
  const cube = p.mesh(new Mesh().box(-.5, -.5, -.5, .5, .5, .5)), sheet = p.mesh(new Mesh().box(0, 0, -.5, 1, 1, .5))
  const skull = p.mesh(new Mesh().slab(GLYPHS.head, 1 / 380, 1, .5)), front = GLYPHS.head[3].length, inner = p.mesh(new Mesh().box(-.44, -.36, -.2, .44, .46, .3))
  const wing = p.mesh((() => { const m = new Mesh(), at = [[0, -.12], [.35, -.42], [1, -.12], [.72, .02], [.62, .26], [.42, .06], [.24, .32], [0, .16]].map(([x, y]) => m.point(x, y, 0, 0, 0, 1)); for (let i = 1; i < 7; i++) m.list.push(at[0], at[i], at[i + 1]); return m })())
  const kit = { p, cube, sheet, cone, sharp, ball, wing }
  // Rooms are built anew for each size of the window.
  kit.room = (old, list) => { for (const r of old) r.mesh.free(); return list.map((r) => ({ ...r, mesh: p.mesh(r.mesh) })) }
  kit.box = (x0, y0, z0, x1, y1, z1, more) => ({ mesh: cube, model: new Float32Array([x1 - x0, 0, 0, 0, 0, y1 - y0, 0, 0, 0, 0, z1 - z0, 0, (x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, 1]), tone: BLACK, ...more })
  kit.bat = (things, x, y, z, big, flap, look = { tone: [.3, 0, 1] }) => { for (const w of [-1, 1]) things.push({ mesh: wing, model: times(times(place3(x, y, z), spun(around(0, 1, 0, -w * flap), 0, 0, 0)), new Float32Array([w * big, 0, 0, 0, 0, big, 0, 0, 0, 0, big, 0, 0, 0, 0, 1])), ...look, dim: false }) }
  // The head throws no shadow of its own: the lamp is in it.
  // `shut`: it sees nothing. `hidden`: only its eyes and mouth show.
  kit.head = (things, q, at, size, shut, hidden) => {
    const own = times(spun(q, ...at, size), place3(-.5, -.47, 0)), t = { mesh: skull, model: own, kind: 5, dim: false }
    things.push({ mesh: inner, model: spun(q, ...at, size * .8), kind: 5, tone: [0, shut ? 0 : 3, 3], dim: false }, { ...t, n: front * 2, tone: hidden ? BLACK : [0, 2, 3] }, { ...t, from: front * 2, n: skull.n - front * 2, tone: hidden ? BLACK : [0, .6, 3] })
  }
  // The vampire. body: { at, tall, lean, sway, lift, hands, grip }
  kit.vampire = (things, body, time) => {
    const s = body.tall, model = times(spun(around(0, 0, 1, body.lean ?? 0), ...body.at, s), place3(0, 0, 0, 1, -1)), sway = body.sway ?? 0, lift = body.lift ?? 0
    const world = (q) => [0, 1, 2].map((r) => model[r] * q[0] + model[4 + r] * q[1] + model[8 + r] * q[2] + model[12 + r])
    things.push(
      { mesh: wear.coat, model, kind: 4, tone: CLOTH, wind: [.6, 0, sway * .7, lift * .22] },
      { mesh: wear.neck, model, tone: [.5, 1.3, 2] },
      { mesh: wear.collar, model, kind: 4, tone: [...CLOTH, 4], wind: [-9, -8, 0, 0] },
      { mesh: wear.cape, model, kind: 4, tone: [...CLOTH, 3], wind: [.75, 0, sway, lift] },
      { mesh: wear.shirt, model, tone: [1.6, 1.1, 3] },
      { mesh: wear.bow, model, tone: [1, 1.2, 2] },
    )
    // Arms: the elbow bends out and down
    for (const side of [-1, 1]) {
      const from = world([side * .165, .815, .03]), want = body.hands[side < 0 ? 0 : 1], upper = s * .30, fore = s * .31
      const d = want.map((v, i) => v - from[i]), l = max(hypot(...d), 1), reach = min(l, (upper + fore) * .985), n = d.map((v) => v / l)
      const hand = from.map((v, i) => v + n[i] * reach), along = (upper * upper - fore * fore + reach * reach) / (2 * reach), out = sqrt(max(0, upper * upper - along * along))
      const pole = [side * .7, 1, -.35], k = dot(pole, n), up = pole.map((v, i) => v - n[i] * k), ul = hypot(...up) || 1
      const elbow = from.map((v, i) => v + n[i] * along + up[i] / ul * out), f = hand.map((v, i) => (v - elbow[i]) / fore)
      const cuff = hand.map((v, i) => v - f[i] * s * .045)
      const dim = body.grip < .55
      things.push({ mesh: ball, model: place3(...from, s * .062), kind: 6, tone: CLOTH }, { mesh: cone, model: limb(elbow, from, s * .043), kind: 6, tone: CLOTH }, { mesh: ball, model: place3(...elbow, s * .043), kind: 6, tone: CLOTH },
        { mesh: cone, model: limb(cuff, elbow, s * .046), kind: 6, tone: CLOTH }, { mesh: cone, model: limb(hand, cuff, s * .034), tone: [1.5, .9, 3] }, { mesh: ball, model: place3(...hand, s * .03), tone: [1.6, 1, 3], dim })
      const across = (() => { const c = cross(f, [0, 0, 1]), l = hypot(...c); return l > .2 ? c.map((v) => v / l) : [1, 0, 0] })(), grip = body.grip ?? 0
      for (let i = 0; i < 5; i++) {
        const a = (i - 2) * .30, thumb = i === 0 ? .7 : 1, bend = .25 + grip * .6 + .12 * sin(time * 3 + i * 1.3 + side), dir = f.map((v, k) => v * cos(a) + across[k] * sin(a) * side)
        const tipz = [0, 0, 1].map((v, k) => v * bend + dir[k] * (1 - bend * .3)), mid = hand.map((v, k) => v + dir[k] * s * .068 * thumb), end = mid.map((v, k) => v + tipz[k] * s * .10 * thumb)
        things.push({ mesh: cone, model: limb(hand, mid, s * .0135), tone: [1.6, 1, 3], dim }, { mesh: sharp, model: limb(mid, end, s * .012), tone: [1.6, 1.2, 3], dim })
      }
    }
  }
  // Pillars and pointed arches along a hall. `right` says how much further out the right ones stand.
  kit.nave = (ribs, w, floor, L, depths, right = 1) => {
    const cx = w / 2, side = max(w * .60, floor * .66), spring = floor * .16, r = floor * .055, cols = depths.map((z) => z * floor), out = (s) => cx + s * side * (s > 0 ? right : 1)
    cols.forEach((z, i) => {
      for (const s of [-1, 1]) {
        const x = out(s)
        ribs.turned([[floor, r * 1.9], [floor - r * .8, r * 1.9], [floor - r * 1.2, r * 1.25], [floor - r * 2, r], [spring + r * 2, r], [spring + r * 1.2, r * 1.2], [spring + r * .6, r * 1.9], [spring - r * .6, r * 1.9]], 16, (a) => 1 + .07 * cos(a * 8), x, z)
        ribs.rib(arch([x, z], [x, i + 1 < cols.length ? cols[i + 1] : L], spring, floor * .42), [1, 0, 0], r * 1.3, r * 1.1)
        ribs.rib(arch([x, z], [x + s * side * .55, z], spring, floor * .3), [0, 0, 1], r, r)
      }
      ribs.rib(arch([out(-1), z], [out(1), z], spring, floor * .95, 12), [0, 0, 1], r * 1.5, r * 1.5)
      if (i + 1 < cols.length) for (const s of [-1, 1]) ribs.rib(arch([out(-s), z], [out(s), cols[i + 1]], spring, floor * .95, 12), [0, 0, 1], r * .7, r * .7)
    })
    return { cx, side, r }
  }

  return kit
}

// The scenes of the film. They ask for what is seen of them, and the picture is painted once they all have.
export function castle(canvas) {
  const kit = tools(canvas)
  if (!kit) return null
  const { p } = kit
  let asked = []
  return {
    canvas, slower: p.slower,
    hall: hall(kit), crypt: crypt(kit), shaft: shaft(kit), stairs: stairs(kit),
    ask(part) { asked.push(part) },
    show() {
      const parts = asked
      asked = []
      canvas.hidden = !parts.length
      if (!parts.length) return
      const things = [], lamp = [0, 0, 0]
      let all = 0
      for (const { things: list, shift = [0, 0, 0], lamp: at, share = 1 } of parts) {
        for (const t of list) {
          const model = t.model ? new Float32Array(t.model) : place3(0, 0, 0)
          for (let i = 0; i < 3; i++) model[12 + i] += shift[i]
          things.push({ ...t, model })
        }
        at.forEach((v, i) => { lamp[i] += (v + shift[i]) * share })
        all += share
      }
      p.paint(things, { ...parts[0], ...parts.at(-1).over, things: null, lamp: lamp.map((v) => v / all) })
    },
  }
}

// The hall of the headline
function hall({ p, room, nave, vampire, head: skull, bat }) {
  let wide, high, floor, size, stone, rooms = [], moon_
  const pieces = [], letters = new Map(), glyph = (c) => { if (!letters.has(c)) letters.set(c, p.mesh(new Mesh().slab(GLYPHS[c], .001, -1, .20))); return letters.get(c) }
  return {
    pieces, get size() { return size },
    build(w, h, ground, em, rows, small, moonAt) {
      ;[wide, high, floor, moon_] = [w, h, ground, moonAt]
      size = small ? min(w * .33, ground * .24) : min(ground * .29, w * .2)
      stone = floor * .11
      const wall = new Mesh(), ribs = new Mesh(), tiles = new Mesh(), panes = new Mesh(), L = -floor * 1.75, top = -floor * .95
      const { cx, side, r } = nave(ribs, w, floor, L, [-.42, -.95, -1.48], 1.55)
      tiles.box(-w, floor, L * 1.1, w * 2, floor + stone, 0)
      wall.box(-w * 2, top * 2, L - stone, w * 3, floor, L)
      for (const s of [-1, 1]) wall.box(cx + s * side * 2 - stone, top * 2, L, cx + s * side * 2 + stone, floor, floor)
      // One great window with the moon in it, behind him
      const far = 1 - L / (floor * 1.5), mx = w / 2 + (moonAt[0] - w / 2) * far, my = floor / 2 + (moonAt[1] - floor / 2) * far, round = moonAt[2] * far
      const half = round * 1.5, base = floor * .66, up = my - round * .1, frame = [[mx - half, base, L + 2], ...arch([mx - half, L + 2], [mx + half, L + 2], up, round * 2, 12), [mx + half, base, L + 2]]
      const k = panes.point(mx, floor * .3, L + 2, 0, 0, 1)
      frame.forEach((q, i) => { panes.point(...q, 0, 0, 1); if (i) panes.list.push(k, k + i, k + i + 1) })
      panes.list.push(k, k + frame.length, k + 1)
      ribs.rib(frame.map(([a, b, c]) => [a, b, c + r * .4]), [0, 0, 1], r * 2, r * 1.4)
      for (const x of [-.33, .33]) ribs.box(mx + x * half - r * .35, up - round * 1.5, L, mx + x * half + r * .35, base, L + r)
      for (const y of [.08, .54]) ribs.box(mx - half, mix(up, base, y) - r * .3, L, mx + half, mix(up, base, y) + r * .3, L + r)
      const moon = new Mesh(), o = moon.point(mx, my, L + 4, 0, 0, 1)
      for (let i = 0; i <= 40; i++) { moon.point(mx + cos(i / 20 * PI) * round, my + sin(i / 20 * PI) * round, L + 4, 0, 0, 1); if (i) moon.list.push(o, o + i, o + i + 1) }
      rooms = room(rooms, [
        { mesh: wall, kind: 1, tone: [.8, 0, 2], brick: stone * 3 },
        { mesh: ribs, tone: [1, .04, 2.3] },
        { mesh: tiles, kind: 2, tone: [.85, 0, 2.6], brick: stone * 2 },
        { mesh: panes, kind: 5, tone: [0, .55, 1.5], dim: false },
        { mesh: moon, kind: 5, tone: [0, 3, 3], dim: false },
      ])
      pieces.length = 0
      rows.forEach(([text, x, y], row) => {
        for (const c of text) {
          const g = GLYPHS[c]
          if (!g) { x += em * .22; continue }
          const xs = g[1].filter((_, i) => i % 2 === 0), ys = g[1].filter((_, i) => i % 2), box = [min(...xs), max(...xs), min(...ys), max(...ys)].map((v) => v * .001 * em)
          const mid = [(box[0] + box[1]) / 2, -(box[2] + box[3]) / 2]
          pieces.push({ c, row, em, mesh: glyph(c), mid, half: [(box[1] - box[0]) / 2, (box[3] - box[2]) / 2, em * .1], home: [x + mid[0], y + mid[1], -em * .1], at: [x + mid[0], y + mid[1], -em * .1], q: [0, 0, 0, 1], v: [0, 0, 0], w: [0, 0, 0], loose: 0 })
          x += g[0] * .001 * em
        }
      })
    },
    ask({ time, cell, eye, head, body, fright, flash, worn, level, dark = -1, goal }) {
      // The lights are out, and nobody was alone. All of them look at the visitor.
      if (dark >= 0) {
        const things = [], [gx, gy] = goal ?? [wide / 2, floor / 2]
        for (let i = 0; i < 26; i++) {
          const a = i * 2.39996, r = sqrt((i + .6) / 26), z = -floor * (.1 + (i * 7 % 11) * .09), far = 1 - z / eye[2], x = wide / 2 + cos(a) * r * wide * .52, y = floor * .52 + sin(a) * r * floor * .46
          const blinks = sin(time * 1.7 + i * 4.1) > .985
          if (dark < .25 + (i * 11 % 26) * .05 || blinks) continue
          skull(things, qmul(around(0, 1, 0, limit((gx - x) / wide * 1.4, .8)), around(1, 0, 0, limit((y - gy) / floor * .9, .6))), [eye[0] + (x - eye[0]) * far, eye[1] + (y - eye[1]) * far, z], size * (.45 + (i * 5 % 7) * .09), false, true)
        }
        return { things, wide, high, cell, eye, lamp: [wide / 2, floor / 2, -floor * 4], far: floor * 5, time, fog: [0, 2.4], reach: floor, edge: floor }
      }
      const things = [...rooms]
      vampire(things, body, time)
      skull(things, head.q, head.at, size)
      for (const l of pieces) {
        const m = times(spun(l.q, ...l.at), place3(-l.mid[0], -l.mid[1], 0, l.em))
        const n = GLYPHS[l.c][3].length * 2
        things.push({ mesh: l.mesh, model: m, n, kind: 3, tone: [.9, 3, 3] }, { mesh: l.mesh, model: m, from: n, n: l.mesh.n - n, tone: [1, .25, 2.2] })
      }
      // Bats before the moon. Noise in the hall drives them off, and they come back.
      for (let i = 0; i < 6; i++) {
        const a = time * (.5 + i * .07) + i * 2.4, r = floor * (.13 + .035 * (i % 3)) * (1 + fright * 3), z = -floor * (.7 + .14 * i), far = 1 - z / eye[2]
        const x = eye[0] + (moon_[0] - eye[0] + cos(a) * r * 1.5) * far, y = eye[1] + (moon_[1] - eye[1] + sin(a * 1.3) * r * .8 - fright * floor * .5) * far, f = sin(time * (13 + i) * (1 + fright) + i) * .9, big = floor * .05 * far
        bat(things, x, y, z, big, f)
      }
      return { things, wide, high, cell, eye, lamp: head.at.map((v, i) => v - (i === 2 ? worn * body.tall * .35 : 0)), far: floor * 9, time, fog: [.35 + flash, 2.4], reach: floor * 1.05, edge: floor, level }
    },
  }
}

// A coffin as long as 2.3 of its heights, lying with its lid to the viewer
const LID = [[-1.15, -.3], [-.62, -.5], [1.15, -.36], [1.15, .36], [-.62, .5], [-1.15, .3]]
const lid = (grow, deep) => new Mesh().slab([0, LID.flatMap(([x, y]) => [x * (1 - (1 - grow) * .45), y * grow]), [6], [0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5], 1], 1, 1, deep)

// The crypt: memory is weight.
function crypt({ p, room, nave, head: skull, cube, box, bat }) {
  let rooms = [], w, h, floor, r
  const whole = p.mesh(lid(1, .9)), rim = p.mesh(lid(.9, .94)), face = p.mesh(lid(.78, .98))
  const cross_ = p.mesh(new Mesh().box(-.42, -.045, 0, .5, .045, .52).box(-.12, -.22, 0, -.03, .22, .52)), dots = p.mesh(new Mesh().box(-.86, -.05, 0, -.78, .05, .52).box(-.72, -.05, 0, -.64, .05, .52).box(-.58, -.05, 0, -.50, .05, .52))
  const coffin = (things, at, turn, size, red) => {
    const model = spun(around(0, 0, 1, turn), ...at, size)
    things.push({ mesh: whole, model, ...(red ? { kind: 5, tone: [0, 1.3, 3] } : { tone: [.9, .12, 2] }) }, { mesh: rim, model, tone: red ? BLACK : [0, 3, 3] }, { mesh: face, model, ...(red ? { kind: 5, tone: [0, 2, 3] } : { tone: [.8, .05, 1.3] }) }, { mesh: cross_, model, tone: [0, 3, 3] }, { mesh: dots, model, tone: [0, 3, 3] })
  }
  return {
    build(wide, high, ground) {
      ;[w, h, floor] = [wide, high, ground]
      const wall = new Mesh(), ribs = new Mesh(), tiles = new Mesh(), stone = floor * .12, L = -floor * 1.9
      const { cx, side } = nave(ribs, w, floor, L, [-.35, -1, -1.6])
      r = floor * .055
      tiles.box(-w * 1.5, floor, L * 1.1, w * 2.5, floor + stone, 0)
      wall.box(-w * 2, -floor * 2, L - stone, w * 3, floor, L)
      for (const s of [-1, 1]) wall.box(cx + s * side * 1.7 - stone, -floor * 2, L, cx + s * side * 1.7 + stone, floor, floor)
      wall.box(-w * 2, -floor * 2 - stone, L, w * 3, -floor * 2, floor)
      rooms = room(rooms, [{ mesh: wall, kind: 1, tone: [.9, 0, 2], brick: stone * 3 }, { mesh: ribs, tone: [1, .04, 2.3] }, { mesh: tiles, kind: 2, tone: [.85, 0, 2.6], brick: stone * 2, dim: false }])
    },
    ask({ time, mid, half, turn, rise, big, leans, tall, own, less, spin, head, nods, size, front, out, up, since }) {
      const z = -floor * .34, things = [...rooms, box(-w, floor, -2, w * 2, h * 1.02, 1)]
      const plank = around(0, 0, 1, turn)
      things.push({ mesh: cube, model: times(spun(plank, mid, floor - rise, z), new Float32Array([half * 2.05, 0, 0, 0, 0, r * .8, 0, 0, 0, 0, tall * .95, 0, 0, r * .4, 0, 1])), tone: [1, .1, 2.6] })
      for (const s of [-1, 1]) things.push({ mesh: cube, model: times(spun(around(0, 0, 1, s * .5), mid, floor - rise * .45, z + s * 2), new Float32Array([rise * .42, 0, 0, 0, 0, rise * 1.1, 0, 0, 0, 0, tall * .5, 0, 0, 0, 0, 1])), tone: [1, .1, 2.3] })
      coffin(things, [...big, z], leans, tall, false)
      // The light one flies towards the glass, and the head with it.
      const to = [-up * w * .12, 0, z + up * floor * .42 + out], lamp = [head[0] + to[0], head[1], to[2] - out + max(front, out) + size * .1]
      coffin(things, [own[0] + to[0], own[1], to[2]], spin, less, true)
      skull(things, qmul(around(0, 1, 0, sin(time * 1.3) * .25), around(0, 0, 1, nods)), lamp, size)
      // What the blow breaks loose
      if (since > 0 && since < 2.6) for (let i = 0; i < 22; i++) {
        const a = i * 2.4, v = floor * (.5 + (i * 7 % 5) * .16), x = big[0] + tall * 1.1 * cos(a * 1.7) + cos(a) * v * .6 * since, y = floor - v * 2 * since + floor * 1.9 * since * since, s = tall * (.05 + (i * 5 % 7) * .02)
        if (y < floor + s) things.push({ mesh: cube, model: spun(around(.6, .5, .62, since * (4 + i % 5)), x, y, z + sin(a) * v * .5 * since + tall * .3, s), tone: [1.2, .2, 2.5] })
      }
      for (let i = 0; i < 4; i++) { const a = time * (.7 + i * .1) + i * 1.7, f = since > 0 ? exp(-since * .5) : 0; bat(things, w / 2 + cos(a) * w * (.34 + f * .2), floor * (.02 + .07 * i - f * .2) + sin(a * 1.4) * floor * .08, -floor * (.5 + .2 * i), floor * .055, sin(time * (14 + i)) * .9) }
      return { things, wide: w, high: h, lamp, far: floor * 9, time, fog: [.32 + (since > 0 ? exp(-since * 5) * .7 : 0), 2.4], reach: floor * 1.1 }
    },
  }
}

// The shaft: context is a long way down. Both papers hang in it to scale.
function shaft({ room, vampire, head: skull, sheet, box, cube, bat }) {
  let rooms = [], w, h, floor, long
  return {
    // long: how far the longer paper reaches
    build(wide, high, ground, length) {
      ;[w, h, floor, long] = [wide, high, ground, length]
      const wall = new Mesh(), ribs = new Mesh(), stone = h * .09, L = -h * .95, side = max(w * .66, h * .55), cx = w / 2, low = long + h * 2, top = -h * .75
      wall.box(cx - side * 2, top, L - stone, cx + side * 2, low, L)
      for (const s of [-1, 1]) wall.box(cx + s * side - (s < 0 ? stone : 0), top, L, cx + s * side + (s > 0 ? stone : 0), low, h * .6)
      // Ledges and arches pass by, and show how fast it goes.
      for (let y = h * .5, i = 0; y < low; y += h * .62, i++) {
        ribs.box(cx - side, y, L, cx + side, y + stone * .5, L + stone * .7)
        for (const s of [-1, 1]) ribs.box(cx + s * side - stone * .7, y, L, cx + s * side + stone * .7, y + stone * .5, h * .3)
        for (const x of [-.5, 0, .5]) ribs.rib(arch([cx + (x - .22) * side, L + 2], [cx + (x + .22) * side, L + 2], y - h * .14, h * .22), [0, 0, 1], stone * .8, stone * .35)
      }
      for (const s of [-1, 1]) for (const z of [L + stone * .5, L * .4]) ribs.turned([[top, stone * .42], [low, stone * .42]], 12, () => 1, cx + s * side * .985, z)
      rooms = room(rooms, [{ mesh: wall, kind: 1, tone: [.95, 0, 2], brick: stone * 2.6 }, { mesh: ribs, tone: [1.1, .04, 2.4] }])
    },
    // wall: how far the shaft has gone by. from: where each paper starts, cuts: how long it still is, scraps: what is torn off
    ask({ time, papers, wall, from, cuts, scraps, each, ends, end, body, tall, hands, headAt, tilt, roll, size, lift, lost, line }) {
      const go = [0, wall, 0], things = rooms.map((r) => ({ ...r, model: place3(...go) }))
      const paper = (k, m, begins) => things.push({ mesh: sheet, model: m, kind: 7, tone: [0, k ? 2 : 3, 3, begins], brick: line, wind: ends[k].map((v) => v * each) })
      ends.forEach((list, k) => {
        const [x0, x1] = [papers[k * 2], papers[k * 2 + 1]], length = min(list[3] * each + end, cuts[k])
        if (length > 1) paper(k, new Float32Array([x1 - x0, 0, 0, 0, 0, length, 0, 0, 0, 0, 3, 0, x0, from[k], -4, 1]), 0)
      })
      for (const { k, q, at: [x, y, z], long: high, begins } of scraps) {
        const wide = papers[k * 2 + 1] - papers[k * 2]
        paper(k, times(times(spun(q, x, y, z), place3(-wide / 2, -high / 2, 0)), new Float32Array([wide, 0, 0, 0, 0, high, 0, 0, 0, 0, 3, 0, 0, 0, 0, 1])), begins)
      }
      things.push(box(-w, floor, -1, w * 2, h * 1.02, 1))
      vampire(things, { at: body, tall, lean: 0, sway: sin(time * 1.4) * .05, lift, hands, grip: lost > .5 ? 0 : .5 }, time)
      skull(things, qmul(around(0, 1, 0, tilt), around(0, 0, 1, sin(time * 1.2) * .05 + roll)), headAt, size)
      for (let i = 0; i < 5; i++) { const a = time * (.6 + i * .13) + i * 1.9; bat(things, w / 2 + cos(a) * w * .42, h * (.12 + .15 * i) + sin(a * 1.6) * h * .1 - lift * h * .12, -h * (.3 + .1 * i), h * .034, sin(time * (15 + i)) * .9) }
      // The light comes from a little behind him, so that he stands out from the walls and the beams pass him.
      return { things, wide: w, high: h, lamp: [headAt[0], headAt[1] - size * .1, headAt[2] - h * .2], far: h * 9, time, fog: [.30, 2.4], reach: h * .85 }
    },
  }
}

// Where somebody stands on the stairs who has come so far, from 0 to 1: how far from their middle, and how high
export function climb([, top, land, tread, rise, many], come, last) {
  const at = min(1, come) * (many + 1), k = min(Math.floor(at), many), t = at - k, rest = many - k
  return rest < 1 ? [land - tread * .5 + (last - land + tread * .5) * t, top] : [land + tread * (rest - .5 - t), top + (rest - smooth(.05, .6, t)) * rise]
}

// The stairs: whoever is up first has the light.
function stairs({ room, vampire, head: skull, cube, ball, cone, box, bat, p }) {
  let w, h, rooms = []
  const sky = p.mesh(new Mesh().box(-.5, -.5, 0, .5, .5, 0))
  return {
    build(wide, high) {
      ;[w, h] = [wide, high]
      // Towers on the horizon
      const far = new Mesh(), z = -h * 1.5
      for (const [x, wide_, top] of [[-.62, .10, .10], [-.44, .13, .17], [-.24, .06, .02], [.27, .07, .06], [.47, .14, .14], [.70, .10, .04]]) {
        const cx = w / 2 + x * w * 1.75, r = wide_ * h * .8, y = h * (.42 - top)
        far.turned([[h * 2, r], [y, r], [y, r * 1.25], [y - r * .5, r * 1.25], [y - r * .5, r * 1.1], [y - r * 3.4, r * .02]], 8, () => 1, cx, z)
      }
      rooms = room(rooms, [{ mesh: far, tone: [.7, 0, 1.4] }])
    },
    // steps: [middle, top, half a landing, tread, rise, many, size]; theirs and ours from 0 to 1; since: how long Chromium's stairs are gone;
    // carry: how far each is lifted off the stairs; strike: where the head hits, and how much it is there
    ask({ time, steps, theirs, ours, carry, strike, night, since, cell }) {
      const [mid, top, land, tread, rise, many, size] = steps, back = -h * .62, on = -h * .22, day = night < .5
      const things = [{ mesh: sky, model: new Float32Array([w * 6, 0, 0, 0, 0, h * 6, 0, 0, 0, 0, 1, 0, w / 2, h / 2, -h * 2.2, 1]), kind: 8, tone: [0, 0, 3, night], dim: false }, ...rooms]
      const stone = { tone: [1.1, 0, 2.6] }
      things.push(box(mid - land, top, back, mid + land, h * 1.4, -3, stone), box(mid - land, top + rise * .3, -4, mid + land, h * 1.4, 0))
      const drops = []
      for (const s of [-1, 1]) for (let i = 1; i <= many; i++) {
        const done = many - i < (s < 0 ? theirs : ours) * (many + 1) - .4, t = s < 0 && since > 0 ? max(0, since - .22 - i * .045) : 0, y = top + i * rise + 4.5 * size * t * t
        const x0 = mid + s * (land + (i - 1) * tread), x1 = x0 + s * tread, [a, b] = [min(x0, x1), max(x0, x1)]
        drops.push(y)
        if (y > h * 1.3) continue
        things.push(box(a, y, back, b, h * 1.4 + y, -3, stone), box(a, y + rise * .36, -4, b, h * 1.4 + y, 0), box(a, y, -4, b, y + rise * .36, 0, { tone: done ? [0, s < 0 ? 3 : 2, 3] : BLACK, dim: false }))
      }
      // He glides, and wears the head once he is up.
      const [ox_, oy_] = climb(steps, ours, size * .02), ox = ox_ + carry[1][0], oy = oy_ + carry[1][1], up = ours >= 1, tall = size * 1.02, hs = size * .42, neck = [mid + ox, oy - tall * .985 - hs * .3, on]
      const rests = [mid, top - size * (1.12 + .03 * sin(time * 1.6)), on], lamp = mix3(up ? neck : rests, [strike[0], strike[1], on + size * .2], strike[2]), near_ = min(1, ox / (size * 1.4))
      const body = { at: [mid + ox, oy, on], tall, lift: min(1, hypot(...carry[1]) / size), sway: up ? sin(time * 2) * .05 : .28 - limit(carry[1][0] / size, .5), lean: up ? 0 : -.1, grip: up ? 0 : .3, hands: [-1, 1].map((s) => (up
        ? [mid + s * tall * .55, oy - tall * (1.0 + .05 * sin(time * 9 + s)), on + tall * .1]
        : mix3([rests[0] + hs * .6 + (s > 0 ? hs * .3 : 0), rests[1] + s * hs * .3, on], [mid + ox - tall * .5, oy - tall * (.85 + .12 * s + .03 * sin(time * 6 + s)), on + tall * .1], near_))) }
      vampire(things, body, time)
      skull(things, qmul(around(0, 1, 0, up ? sin(time * 2.4) * .4 : .3 * sin(time * .9)), around(0, 0, 1, sin(time * (up ? 9 : 1.1)) * .06 + strike[2] * 1.4)), lamp, hs)
      // Somebody bent under a display, whose stairs are gone when he comes too late
      const [px, py] = climb(steps, theirs, size * .75), fell = max(0, since - .3), x = mid - px + carry[0][0], y = py + carry[0][1] + 4.5 * size * fell * fell, s = size * .84, kicks = hypot(...carry[0]) > size * .1, swing = kicks ? sin(time * 17) : theirs >= 1 ? 0 : sin(theirs * (many + 1) * PI * 2)
      if (y < h * 1.4) {
        const cloth = { tone: [.5, 0, 1.4], kind: 6 }, bar = (a, b, r) => things.push({ mesh: cone, model: limb([x + a[0] * s, y - a[1] * s, on + (a[2] ?? 0) * s], [x + b[0] * s, y - b[1] * s, on + (b[2] ?? 0) * s], r * s), ...cloth })
        for (const k of [-1, 1]) { const g = swing * k; bar([-.02, .44, k * .05], [.13 + g * .05, .22, k * .06], .075); bar([.13 + g * .05, .22, k * .06], [g * .17, .02 + max(0, g) * .03, k * .06], .05); bar([g * .17 - .03, .025, k * .06], [g * .17 + .13, .02, k * .06], .035) }
        bar([-.02, .42], [.02, .62], .11); bar([.02, .60], [.17, .76], .10)
        things.push({ mesh: ball, model: place3(x + .27 * s, y - .81 * s, on, s * .085), ...cloth })
        for (const k of [-1, 1]) { bar([.12, .70, k * .1], [.20, .50, k * .13], .04); bar([.20, .50, k * .13], [-.10, .56, k * .16], .035) }
        const q = around(0, 0, 1, -.32), m = spun(q, x - .24 * s, y - (.86 - abs(swing) * .012) * s, on)
        things.push({ mesh: cube, model: times(m, new Float32Array([s * .80, 0, 0, 0, 0, s * .54, 0, 0, 0, 0, s * .32, 0, 0, 0, 0, 1])), tone: [.8, 0, 1.6] })
        for (let i = 0; i < 5; i++) things.push({ mesh: cube, model: times(m, new Float32Array([s * .66, 0, 0, 0, 0, s * .045, 0, 0, 0, 0, s * .02, 0, 0, (i - 2) * s * .082, s * .165, 1])), tone: [0, 3, 3], dim: false })
      }
      for (let i = 0; i < 5; i++) { const a = time * (.5 + i * .1) + i * 2.1; bat(things, mid + cos(a) * w * .36, top - size * .3 + sin(a * 1.5) * size * .7, -h * (.8 + .1 * i), h * .04, sin(time * (13 + i)) * .9) }
      return { things, wide: w, high: h, cell, lamp: up ? [lamp[0], lamp[1] + hs * .2, on - size * .8] : lamp, far: h * 9, time, fog: [day ? 0 : .30, 2.4], reach: h * .8 }
    },
  }
}

// The game: the head follows, is held, thrown, fetched, and worn for a while. The headline's letters are its pins.
const FOLLOWS = 0, HELD = 1, FLIES = 2, WORN = 3, SOUGHT = 4, LIFTED = 5
export const turned = (q, v) => { const u = q, w = q[3], t = cross(u, v).map((n) => n * 2), c = cross(u, t); return v.map((n, i) => n + w * t[i] + c[i]) }
const untwist = ([a, b, c, d]) => [-a, -b, -c, d]
export const toward = (q, to, k) => { const s = q[0] * to[0] + q[1] * to[1] + q[2] * to[2] + q[3] * to[3] < 0 ? -1 : 1; return qnorm(q.map((v, i) => v + (to[i] * s - v) * k)) }
export const near = (dt, speed) => 1 - exp(-dt * speed)

// Loose blocks: { at, q, v, w, half, m, home, row, loose }. env says how large the world is and what the head does in it.
export function bodies(env) {
  const loosen = (l) => {
    if (l.loose === 1) return
    l.loose = 1
    env.noise(0)
    // What stood on it comes down too.
    for (const o of env.pieces) if (!o.loose && o.row === l.row - 1 && abs(o.home[0] - l.home[0]) < (o.half[0] + l.half[0]) * .75) o.falls ??= .12 + Math.random() * .25
  }
  const push = (l, r, j) => { const k = 3 / (l.m * dot(l.half, l.half)), t = cross(r, j); for (let i = 0; i < 3; i++) { l.v[i] += j[i] / l.m; l.w[i] += t[i] * k } }
  const speedAt = (l, r) => cross(l.w, r).map((v, i) => v + l.v[i])
  const hitByHead = (l) => {
    const R = env.size * .44, d = env.head.at.map((v, i) => v - l.at[i])
    if (dot(d, d) > (R + hypot(...l.half)) ** 2) return
    const own = turned(untwist(l.q), d), on = own.map((v, i) => max(-l.half[i], min(l.half[i], v))), gap = own.map((v, i) => v - on[i]), far = hypot(...gap)
    if (far >= R) return
    const n = far > .01 ? turned(l.q, gap.map((v) => v / far)) : [0, -1, 0], r = turned(l.q, on), rel = speedAt(l, r).map((v, i) => env.head.v[i] - v), fast = -dot(rel, n)
    if (!l.loose) { if (env.held && hypot(...env.head.v) < env.big * .25) return; loosen(l) }
    for (let i = 0; i < 3; i++) (env.held ? l.at : env.head.at)[i] += n[i] * (R - far) * (env.held ? -1 : 1)
    if (fast <= 0) return
    const M = env.held ? 6 : 2.2, k = 1.45 * fast / (1 / M + 1 / l.m), j = n.map((v) => -v * k)
    push(l, r, j)
    // Some of it goes up and back into the hall, so that it's worth looking at.
    l.v[1] -= fast * .22; l.v[2] -= fast * .12; l.w[1] += (Math.random() - .5) * 9; l.w[2] += env.head.v[0] / env.big * 1.2
    if (env.flying) for (let i = 0; i < 3; i++) env.head.v[i] -= j[i] / M * .8
    env.noise(.35)
  }
  const beads = (l) => { const [a, b] = l.half, r = min(a, b) * .82, far = max(a, b) - r, up = b > a; return [-1, 0, 1].map((k) => { const p = turned(l.q, up ? [0, far * k, 0] : [far * k, 0, 0]); return [p, r] }) }
  const meet = (a, b) => {
    const d = a.at.map((v, i) => v - b.at[i])
    if (dot(d, d) > (hypot(...a.half) + hypot(...b.half)) ** 2) return
    for (const [p, r] of a.beads) for (const [q, s] of b.beads) {
      const g = d.map((v, i) => v + p[i] - q[i]), far = hypot(...g)
      if (far >= r + s || far < .01) continue
      const n = g.map((v) => v / far), rel = speedAt(a, p).map((v, i) => v - speedAt(b, q)[i]), fast = -dot(rel, n)
      if (!b.loose) { if (fast > env.big * .55) loosen(b); else continue }
      if (!a.loose) { if (fast > env.big * .55) loosen(a); else continue }
      const deepIn = (r + s - far) * .25
      for (let i = 0; i < 3; i++) { a.at[i] += n[i] * deepIn; b.at[i] -= n[i] * deepIn }
      if (fast <= 0) continue
      const k = 1.2 * fast / (1 / a.m + 1 / b.m) / 1.6
      push(a, p, n.map((v) => v * k)); push(b, q, n.map((v) => -v * k))
    }
  }
  const fall = (l, dt) => {
    l.v[1] += env.big * 3.6 * dt
    for (let i = 0; i < 3; i++) l.at[i] += l.v[i] * dt
    const a = hypot(...l.w)
    if (a > .001) l.q = qnorm(qmul(around(...l.w.map((v) => v / a), a * dt), l.q))
    const k = exp(-dt * .5)
    l.v = l.v.map((v) => v * k); l.w = l.w.map((v) => v * exp(-dt * .9))
    let under = 0
    for (let c = 0; c < 8; c++) {
      const r = turned(l.q, [c & 1 ? l.half[0] : -l.half[0], c & 2 ? l.half[1] : -l.half[1], c & 4 ? l.half[2] : -l.half[2]]), y = l.at[1] + r[1] - env.floor
      if (y <= 0) continue
      under = max(under, y)
      const v = speedAt(l, r)
      if (v[1] <= 0) continue
      const lever = cross(r, [0, 1, 0]), K = 1 / l.m + dot(lever, lever) * 3 / (l.m * dot(l.half, l.half)), j = (v[1] > env.big * .5 ? 1.32 : 1) * v[1] / K, slip = hypot(v[0], v[2]) || 1, drag = min(j * .55, slip / K)
      push(l, r, [-v[0] / slip * drag, -j, -v[2] / slip * drag])
    }
    l.at[1] -= under
    if (under) { l.w = l.w.map((v) => v * exp(-dt * 4)); l.v[0] *= exp(-dt * 2); l.v[2] *= exp(-dt * 2) }
    // The hall ends at the glass, and at its walls.
    const most = -l.half[2]
    if (l.at[2] > most) { l.at[2] = most; l.v[2] = -abs(l.v[2]) * .4 }
    if (l.at[2] < -env.floor * 1.5) { l.at[2] = -env.floor * 1.5; l.v[2] = abs(l.v[2]) * .4 }
    const [x0, x1] = [env.edge(l.half[0], l.at[2]), env.edge(env.wide - l.half[0], l.at[2])]
    if (l.at[0] < x0) { l.at[0] = x0; l.v[0] = abs(l.v[0]) * .5 }
    if (l.at[0] > x1) { l.at[0] = x1; l.v[0] = -abs(l.v[0]) * .5 }
  }
  return { loosen, hitByHead, beads, meet, fall, push }
}

export function game(it) {
  const head = { at: [0, 0, 0], v: [0, 0, 0], w: [0, 0, 0], q: [0, 0, 0, 1] }, body = { at: [0, 0, 0], v: 0, hands: [[0, 0, 0], [0, 0, 0]], grip: 0, lean: 0, sway: 0, tall: 1 }
  let does = FOLLOWS, since = 0, idle = 0, hush = 9, fright = 0, flash = 0, worn = 0, big = 1, floor = 1, wide = 1, home = [0, 0], stand = 0, eye = [0, 0, 1], time = 0, started = false
  const go = (to) => { does = to; since = 0 }
  // On the glass, where something is seen, to where it is at depth z
  const deep = (x, y, z) => { const k = 1 - z / eye[2]; return [eye[0] + (x - eye[0]) * k, eye[1] + (y - eye[1]) * k, z] }
  const neck = () => { const s = body.tall; return [body.at[0] + sin(body.lean) * s * .97 , body.at[1] - s * .985 - it.size * .30, body.at[2] + s * .02] }
  const { loosen, hitByHead, beads, meet, fall } = bodies({
    head, get pieces() { return it.pieces }, get size() { return it.size }, get big() { return big }, get floor() { return floor }, get held() { return does === HELD }, get flying() { return does === FLIES },
    edge: (x, z) => deep(x, 0, z)[0], get wide() { return wide },
    noise(much) { hush = 0; fright = min(1, fright + much) },
  })
  const stop = (s, dt) => {
    const R = it.size * .42
    if (head.at[1] > floor - R) {
      head.at[1] = floor - R
      if (head.v[1] > 0) { head.v[1] *= head.v[1] > big * .5 ? -.52 : 0; head.v[0] *= .9 }
      head.v[0] *= exp(-dt * 1.1); head.v[2] *= exp(-dt * 1.1)
      head.w[2] = head.v[0] / R
    }
    const [x0, x1] = [deep(R, 0, head.at[2])[0], deep(wide - R, 0, head.at[2])[0]]
    if (head.at[0] < x0) { head.at[0] = x0; head.v[0] = abs(head.v[0]) * .6 }
    if (head.at[0] > x1) { head.at[0] = x1; head.v[0] = -abs(head.v[0]) * .6 }
    head.v[2] += (-it.size * .3 - head.at[2]) * 14 * dt - head.v[2] * 3 * dt
  }
  const me = {
    head, body, get does() { return does }, get fright() { return fright }, get flash() { return flash }, get worn() { return worn },
    // The letters stand anew after a resize.
    fit({ w, ground, tall, at, rest, look }) {
      ;[wide, floor, stand, home, eye] = [w, ground, at, rest, look]
      big = ground
      body.tall = tall
      body.at = [body.at[0] || at, ground, -ground * .42]
      if (!started) { started = true; body.at[0] = at; head.at = deep(...home, -floor * .3); body.hands = [[at, ground * .5, 0], [at, ground * .5, 0]] }
      for (const l of it.pieces) { l.m = max(.25, l.half[0] * l.half[1] / (it.size * it.size * .16)); l.beads = beads(l) }
    },
    near: (x, y) => { const z = head.at[2], k = 1 - z / eye[2]; return hypot(eye[0] + (head.at[0] - eye[0]) / k - x, eye[1] + (head.at[1] - eye[1]) / k - y) < it.size * .75 },
    take() { go(HELD); idle = 0 },
    // He has it, and everything flies apart.
    crown() {
      go(WORN)
      flash = 1.4
      const on = neck()
      for (const l of it.pieces) { loosen(l); const d = l.at.map((v, i) => v - on[i]), far = hypot(...d) + big * .1; l.v = [d[0] / far * big * 1.6, d[1] / far * big * .8 - big * .9, big * (.2 + .5 * Math.random())]; l.w = [0, 1, 2].map(() => (Math.random() - .5) * 12) }
    },
    drop() {
      if (does !== HELD) return
      const v = hypot(...head.v), most = big * 4.2
      if (v > most) head.v = head.v.map((n) => n * most / v)
      head.w = [head.v[1] / big * 2, head.v[0] / big * 2, head.v[0] / big * 3]
      go(FLIES)
    },
    // goal: where the pointer is, or null. calm: scrolling away, so no games.
    step(dt, goal, calm) {
      time += dt
      since += dt
      hush += dt
      idle = goal ? 0 : idle + dt
      fright = max(0, fright - dt * .25)
      flash *= exp(-dt * 4)
      worn += ((does === WORN || does === LIFTED ? 1 : 0) - worn) * near(dt, 4)
      if (calm && does) go(FOLLOWS)
      const parts = 4, d = dt / parts, on = neck()
      if (does === FOLLOWS || does === HELD) {
        // Left alone it wanders behind the headline, so that the light moves through the letters.
        const [gx, gy] = goal ?? [home[0] + sin(time * .55) * wide * .24, home[1] + sin(time * .8) * floor * .16], z = does === HELD ? -it.size * .12 : -floor * .27
        const to = deep(gx, gy, z), k = does === HELD ? 700 : goal ? 110 : 16, c = does === HELD ? 46 : goal ? 17 : 6
        to[1] = min(to[1], floor - it.size * .45)
        for (let s = 0; s < parts; s++) for (let i = 0; i < 3; i++) { head.v[i] += ((to[i] - head.at[i]) * k - head.v[i] * c) * d; head.at[i] += head.v[i] * d }
        const yaw = max(-.75, min(.75, head.v[0] / big * .55 - (gx / wide - .5) * .7)), roll = max(-.6, min(.6, head.v[0] / big * .22)) + sin(time * 1.1) * .06
        head.q = toward(head.q, qmul(around(0, 0, 1, roll), qmul(around(0, 1, 0, yaw), around(1, 0, 0, max(-.5, min(.5, -head.v[1] / big * .4))))), near(dt, 9))
        // Nobody plays: he fetches it himself.
        if (does === FOLLOWS && idle > 4.5 && since > 4.5 && !calm && hush > 2) go(SOUGHT)
      } else if (does === FLIES) {
        for (let s = 0; s < parts; s++) {
          head.v[1] += big * 3.6 * d
          for (let i = 0; i < 3; i++) head.at[i] += head.v[i] * d
          stop(s, d)
          const a = hypot(...head.w)
          if (a > .001) head.q = qnorm(qmul(around(...head.w.map((v) => v / a), a * d), head.q))
          for (const l of it.pieces) if (l.loose < 2) hitByHead(l)
        }
        if (since > 1.1 && (hypot(...head.v) < big * .25 || since > 2.6)) go(SOUGHT)
        if (since > .3 && hypot(...head.at.map((v, i) => v - on[i])) < it.size * .8) { go(WORN); flash = 1 }
      } else if (does === SOUGHT) {
        const slow = exp(-dt * 5)
        head.v = head.v.map((v) => v * slow)
        for (let i = 0; i < 3; i++) head.at[i] += head.v[i] * dt
        head.at[1] = min(head.at[1], floor - it.size * .42)
        if (abs(body.at[0] - head.at[0]) < body.tall * .33 && since > .35) go(LIFTED)
      } else if (does === LIFTED) {
        const t = smooth(.15, .95, since), from = me.from ?? (me.from = [...head.at])
        head.at = [mix(from[0], on[0], t), mix(from[1], on[1], t) - sin(t * PI) * it.size * .3, mix(from[2], on[2], t) + sin(t * PI) * it.size * .8]
        head.q = toward(head.q, [0, 0, 0, 1], near(dt, 8))
        head.v = [0, 0, 0]
        if (since > 1) { go(WORN); flash = 1 }
      }
      if (does !== LIFTED) me.from = null
      if (does === WORN) {
        const last = goal ? 1.5 : 3.1
        head.at = [...on]
        head.v = [0, 0, 0]
        const windup = goal ? 0 : smooth(1.9, 2.8, since)
        head.at[0] += windup * it.size * .9; head.at[1] += windup * it.size * .5; head.at[2] += windup * it.size * .5
        head.q = toward(head.q, qmul(around(0, 1, 0, sin(since * 2.4) * .5), around(0, 0, 1, since > last - .4 ? sin(time * 60) * .1 : sin(since * 5) * .05)), near(dt, 14))
        if (since > last) {
          if (goal) { go(FOLLOWS); head.v = [-big * 1.2, -big * 1.4, 0] }
          else {
            // He bowls.
            const row = it.pieces.filter((l) => l.row === 1 || l.row === 0), aim = row[Math.floor(Math.random() * row.length)] ?? { home: [0, 0] }, T = .42 + .1 * Math.random()
            head.v = [(aim.home[0] - head.at[0]) / T, (aim.home[1] - head.at[1]) / T - big * 1.8 * T, (-it.size * .1 - head.at[2]) / T]
            head.w = [0, 3, -9]
            go(FLIES)
          }
        }
      }
      // The letters
      const loose = it.pieces.filter((l) => l.loose === 1)
      for (const l of it.pieces) if (l.falls !== undefined && (l.falls -= dt) < 0) { l.falls = undefined; if (!l.loose) { loosen(l); l.w = [0, 0, (Math.random() - .5) * 3] } }
      for (let s = 0; s < parts && (loose.length || does === HELD); s++) {
        if (does === HELD) for (const l of it.pieces) if (l.loose < 2) hitByHead(l)
        for (const l of loose) { fall(l, d); l.beads = beads(l) }
        for (let i = 0; i < it.pieces.length; i++) for (let j = i + 1; j < it.pieces.length; j++) { const [a, b] = [it.pieces[i], it.pieces[j]]; if (a.loose < 2 && b.loose < 2 && (a.loose || b.loose)) meet(a, b) }
      }
      // They rise again, one after the other.
      if (loose.length && does !== HELD && does !== FLIES && hush > 2.1) loose.sort((a, b) => a.home[0] - b.home[0]).forEach((l, i) => { l.loose = 2; l.wait = i * .06; l.age = 0 })
      if (calm) for (const l of loose) { l.loose = 2; l.wait = 0; l.age = 0 }
      for (const l of it.pieces) if (l.loose === 2 && (l.wait -= dt) < 0) {
        l.age += dt
        l.from ??= [[...l.at], [...l.q]]
        const t = min(1, l.age / .85), k = t < .5 ? 4 * t ** 3 : 1 - (2 - 2 * t) ** 3 / 2
        l.at = l.from[0].map((v, i) => mix(v, l.home[i], k) - (i === 2 ? sin(k * PI) * floor * .12 : 0))
        l.q = toward(l.from[1], [0, 0, 0, 1], k)
        if (t === 1) { l.loose = 0; l.at = [...l.home]; l.q = [0, 0, 0, 1]; l.v = [0, 0, 0]; l.w = [0, 0, 0]; l.from = undefined; l.beads = beads(l) }
      }
      // His body glides after his head.
      const want = does === SOUGHT || does === LIFTED ? head.at[0] + (body.at[0] > head.at[0] ? 1 : -1) * body.tall * .24 : stand + (does === FLIES ? max(-1, min(1, (head.at[0] - stand) / wide)) * body.tall * .25 : 0)
      const pull = (max(-1, min(1, (want - body.at[0]) / (big * .35))) * big * (does === SOUGHT ? 1.5 : .9) - body.v) * near(dt, does === LIFTED ? 9 : 4.5)
      body.v += pull
      body.at[0] += body.v * dt
      const stoop = does === SOUGHT || (does === LIFTED && since < .5) ? smooth(.8, .2, abs(body.at[0] - head.at[0]) / body.tall) * smooth(.45, 1, head.at[1] / floor) : 0
      body.lean += ((body.v / big * .22) + (head.at[0] > body.at[0] ? 1 : -1) * stoop * .5 - body.lean) * near(dt, 7)
      body.sway += (max(-.35, min(.35, -body.v / big * .25)) - body.sway) * near(dt, 4)
      const s = body.tall, grab = does === SOUGHT || does === LIFTED
      body.hands = body.hands.map((h, i) => {
        const side = i ? 1 : -1, shoulder = [body.at[0] + side * s * .165, floor - s * .8, body.at[2]]
        let to
        if (grab) to = [head.at[0] + side * it.size * .5, head.at[1] + it.size * .1, head.at[2]]
        else if (does === WORN) {
          const throws = goal ? 0 : smooth(1.7, 2.7, since), cheer = 1 - throws
          to = [body.at[0] + side * s * (.42 * cheer + .2), floor - s * (.98 + .05 * sin(time * 9 + i * 2)) * cheer - s * .95 * throws, body.at[2] + s * .15]
          if (throws) to = mix3(to, [head.at[0] + side * it.size * .5, head.at[1], head.at[2]], throws)
        } else if (does === FLIES) to = [shoulder[0] + side * s * .22 + sin(time * 17 + i) * s * .03, floor - s * (1.05 + .05 * sin(time * 14 + i * 2)), body.at[2] + s * .1]
        else {
          // Always just too short
          const to0 = [head.at[0] + side * it.size * .25, head.at[1] + (i ? .35 : -.15) * it.size, head.at[2]], dir = to0.map((v, k) => v - shoulder[k]), l = hypot(...dir)
          to = shoulder.map((v, k) => v + dir[k] / l * min(l - it.size * 1.05, s * (.5 + .05 * sin(time * 5 + i * 2.2))))
        }
        return mix3(h, to, near(dt, grab ? 14 : 9))
      })
      body.grip += ((grab ? .9 : does === FLIES ? -.3 : .2 + .3 * sin(time * 6)) - body.grip) * near(dt, 8)
    },
  }
  return me
}
