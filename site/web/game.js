// The game: input, sound and words around site/game, which plays and paints itself. Nothing here loads before somebody presses "play".
const W = 480, H = 300, RATE = 24000
const LAYOUT = 1, CHECK = 2, MOCK = 4, PERF = 8, TEST = 16, SESSION = 32, STATE = 64

// What a tool does in here, and what it does in the browser
const TOOLS = [
  [LAYOUT, 'layout', 'you see what hides, and windows give in from the front.', 'names what covers a button, its component and its file'],
  [CHECK, 'check', 'you throw four heads at once.', 'tries phone and desktop, light and dark, and tells what breaks'],
  [MOCK, 'mock', 'bite a 500 and it flies back.', 'plays an answer again, without the server'],
  [PERF, 'perf', 'a kill takes the same kind next to it along.', 'names what makes a page slow; in react, why it renders again'],
  [TEST, 'test', 'a ghost repeats every throw.', 'writes what the agent did as a playwright test'],
  [SESSION, 'session', 'the first hit in a room doesn’t count.', 'takes a login you hand over as a file; the agent never sees its values'],
  [STATE, 'state', 'die once, and come back.', 'saves where the page is, and takes it back there in one call'],
]
const ROOMS = ['there are bugs.', 'something pops up.', 'the button does nothing.', 'saving fails, sometimes.', 'every click lags.', 'the tab eats 4 GB.', 'it passes, sometimes.', 'accept all?']

const RANKS = ['intern', 'junior', 'junior', 'mid-level', 'senior', 'staff', 'principal', 'principal']

const make = (tag, name, text) => {
  const e = document.createElement(tag)
  if (name) e.className = name
  if (text !== undefined) e.textContent = text
  return e
}

const kept = {
  get best() { try { return +localStorage['nosferatab.best'] || 0 } catch { return 0 } },
  set best(n) { try { localStorage['nosferatab.best'] = n } catch { /* It counts for this visit only. */ } },
}

let loaded
function load() {
  return loaded ??= Promise.all([
    fetch(new URL('game.wasm', import.meta.url)).then((r) => { if (!r.ok) throw new Error(`game.wasm: ${r.status}`); return r.arrayBuffer() }).then((b) => WebAssembly.instantiate(b, {})).then((r) => r.instance.exports),
    new Promise((done, fail) => {
      const l = make('link')
      l.rel = 'stylesheet'
      l.href = new URL('game.css', import.meta.url)
      l.onload = done
      l.onerror = () => fail(new Error('game.css is missing'))
      document.head.append(l)
    }),
  ]).then(([w]) => w, (e) => { loaded = null; throw e })
}

function speaker(w) {
  let ctx, out
  const kept = new Map(), last = new Map()
  const sound = (what, n) => {
    const at = w.blood_alloc(n * 4, 16) >>> 0
    const long = w.game_sound(what, at, n)
    const b = ctx.createBuffer(1, long, RATE)
    b.copyToChannel(new Float32Array(w.memory.buffer, at, long), 0)
    w.blood_free(at, n * 4)
    return b
  }
  // The layers of the music run side by side for ever, and only their loudness changes. Each joins as soon as it is made.
  const layers = []
  let t0, heat = 0, boss = false
  const loud = () => [boss ? 0.16 : 0.42, boss ? 0.1 : heat * 0.36, boss ? 0.46 : 0]
  const mix = () => { const l = loud(); layers.forEach((g, i) => g.gain.setTargetAtTime(l[i], ctx.currentTime, 0.4)) }
  function layer(i) {
    if (i > 2 || !ctx || ctx.state === 'closed') return
    const s = ctx.createBufferSource(), g = layers[i] = ctx.createGain()
    s.buffer = sound(100 + i, RATE * 29)
    s.loop = true
    g.gain.value = loud()[i]
    s.connect(g).connect(out)
    t0 ??= ctx.currentTime + 0.05
    s.start(t0 > ctx.currentTime ? t0 : 0, Math.max(0, ctx.currentTime - t0) % s.buffer.duration)
    setTimeout(layer, 250, i + 1)
  }
  return {
    get on() { return !!ctx && ctx.state === 'running' },
    turn(on) {
      if (!ctx && on) {
        ctx = new AudioContext()
        const flat = ctx.createDynamicsCompressor()
        out = ctx.createGain()
        out.gain.value = 0.55
        out.connect(flat).connect(ctx.destination)
        for (let k = 1; k <= 24; k++) kept.set(k, sound(k, RATE * 4))
        setTimeout(layer, 60, 0)
      }
      if (ctx) on ? ctx.resume() : ctx.suspend()
    },
    say(what, loud = 1, pitch = 1, pan = 0) {
      if (!ctx || ctx.state !== 'running' || !kept.has(what) || ctx.currentTime - (last.get(what) ?? -1) < 0.03) return
      last.set(what, ctx.currentTime)
      const s = ctx.createBufferSource(), g = ctx.createGain(), p = ctx.createStereoPanner()
      s.buffer = kept.get(what)
      s.playbackRate.value = pitch
      g.gain.value = loud
      p.pan.value = pan
      s.connect(g).connect(p).connect(out)
      s.start()
    },
    // 0 to 1: how much is going on
    heat(n, banner) { if (Math.abs(n - heat) > 0.1 || banner !== boss) { heat = n; boss = banner; if (ctx) mix() } },
    end() { ctx?.close() },
  }
}

export async function play({ quiet, seed = (Math.random() * 2 ** 31) | 0, clock } = {}) {
  const w = await load()
  const handle = w.game_open(seed)
  const pix = w.blood_alloc(W * H * 4, 16) >>> 0, num = w.blood_alloc(4096, 16) >>> 0
  const back = document.activeElement
  const box = make('dialog', 'arena')
  box.setAttribute('aria-label', 'the game')
  box.tabIndex = -1
  const canvas = make('canvas')
  canvas.width = W
  canvas.height = H
  const paper = canvas.getContext('2d')
  const over = make('div', 'over'), top = make('header'), score = make('output', 'score', '0'), combo = make('span', 'combo'), hearts = make('span', 'hearts'), hint = make('p', 'hint'), card = make('section', 'card')
  const mute = make('button', 'mute'), stop = make('button', 'stop', 'pause')
  score.title = 'your score in this game'
  top.append(score, combo, make('i'), hearts, mute, stop)
  const stick = make('div', 'stick'), dashing = make('button', 'dash', 'dash')
  box.append(canvas, over, top, hint, stick, dashing, card)
  document.body.append(box)
  box.showModal()

  const sound = speaker(w)
  const say = (on) => { wants = on; sound.turn(on); mute.textContent = on ? 'sound on' : 'sound off' }
  mute.onclick = () => { say(!wants); mute.blur() }

  // ---- What the page tells the game
  const keys = new Set(), touch = matchMedia('(pointer: coarse)').matches, calm = matchMedia('(prefers-reduced-motion: reduce)').matches
  box.classList.toggle('touch', touch)
  let wants = false, sight = [W / 2, 60], pressed = 0, moving = [0, 0], aiming = null, cell = 3, cam = [0, 0], busy = false, tools = 0, room = 0, raf = 0, before = 0, taught = 0, mouse = false, over_ = false, shown = 0, still = 0, hp = 3, beat = 0
  const to = (e) => { const r = canvas.getBoundingClientRect(); return [(e.clientX - r.left) / cell, (e.clientY - r.top) / cell] }
  const MOVES = { ArrowUp: [0, -1], ArrowDown: [0, 1], ArrowLeft: [-1, 0], ArrowRight: [1, 0] }
  // The window hears them, because the focus is nowhere once a card's button is gone.
  function key(e) {
    if (e.metaKey || e.ctrlKey || e.altKey) { keys.clear(); return }
    if (busy) {
      if (e.repeat) { e.preventDefault(); return }
      const b = card.querySelectorAll('button')[+e.key - 1]
      if (b && b.dataset.key) b.click()
      return
    }
    if (e.code in MOVES) { keys.add(e.code); up.delete(e.code); e.preventDefault() }
    else if (e.repeat) { if (e.code === 'Space') e.preventDefault() }
    // Thrown by key, the head goes for whoever is nearest, and the mouse isn't needed at all.
    else if (e.code === 'Space') { mouse = false; pressed |= 2; e.preventDefault() }
    else if (e.key.toLowerCase() === 'x' || e.key === 'Shift') pressed |= 1
    else if (e.key.toLowerCase() === 'p') pause()
  }
  // A tap shorter than a frame still counts for one.
  const up = new Set(), unkey = (e) => up.add(e.code), nokeys = () => keys.clear()
  addEventListener('keydown', key)
  addEventListener('keyup', unkey)
  addEventListener('blur', nokeys)
  box.addEventListener('cancel', (e) => { e.preventDefault(); busy ? end() : pause() })
  box.addEventListener('wheel', (e) => { if (!busy) e.preventDefault() }, { passive: false })
  box.addEventListener('contextmenu', (e) => e.preventDefault())
  const fingers = new Map()
  box.addEventListener('pointerdown', (e) => {
    if (busy || e.target.closest('button')) return
    if (e.pointerType === 'mouse') { mouse = true; sight = to(e); pressed |= e.button === 2 ? 1 : 2; return }
    const left = e.clientX < innerWidth / 2
    fingers.set(e.pointerId, { left, x: e.clientX, y: e.clientY })
    box.setPointerCapture(e.pointerId)
    if (left) { stick.style.cssText = `left:${e.clientX}px;top:${e.clientY}px`; stick.classList.add('on') }
  })
  box.addEventListener('pointermove', (e) => {
    if (e.pointerType === 'mouse') { if (e.movementX || e.movementY) { mouse = true; sight = to(e) } return }
    const f = fingers.get(e.pointerId)
    if (!f) return
    const dx = e.clientX - f.x, dy = e.clientY - f.y, l = Math.hypot(dx, dy)
    if (f.left) {
      const k = Math.min(1, l / 46)
      moving = l < 7 ? [0, 0] : [dx / l * k, dy / l * k]
      stick.style.setProperty('--x', `${moving[0] * 34}px`)
      stick.style.setProperty('--y', `${moving[1] * 34}px`)
    } else if (l > 14) aiming = Math.atan2(dy, dx)
  })
  const lift = (e) => {
    const f = fingers.get(e.pointerId)
    if (!f) return
    fingers.delete(e.pointerId)
    if (f.left) { moving = [0, 0]; stick.classList.remove('on') } else if (e.type === 'pointerup') pressed |= 2; else aiming = null
  }
  box.addEventListener('pointerup', lift)
  box.addEventListener('pointercancel', lift)
  dashing.addEventListener('pointerdown', (e) => { pressed |= 1; e.preventDefault() })
  stop.onclick = () => pause()

  function fit() {
    const dpr = devicePixelRatio || 1
    const full = Math.min(innerWidth / W, innerHeight / H)
    cell = Math.max(Math.floor(Math.max(full, innerHeight > innerWidth ? 2 : 1.5) * dpr) / dpr, 1)
    canvas.style.width = `${W * cell}px`
    canvas.style.height = `${H * cell}px`
  }
  addEventListener('resize', fit)
  fit()

  // ---- What the game tells the page
  const f32 = (n) => new Float32Array(w.memory.buffer, num, n)
  const state = () => { w.game_state(handle, num, 18); const a = f32(18); return { hp: a[0], score: a[1], combo: a[2], room: a[3], wave: a[4], waves: a[5], clear: a[6], shake: a[7], head: a[8], dead: a[9], x: a[10], y: a[11], rest: a[12], n: a[13], time: a[14], hx: a[15], hy: a[16], hot: a[17] } }
  const foes = () => { const n = w.game_foes(handle, num, 1000), a = f32(n * 5), all = []; for (let i = 0; i < n; i++) all.push({ kind: a[i * 5], x: a[i * 5 + 1], y: a[i * 5 + 2], state: a[i * 5 + 3], face: a[i * 5 + 4] }); return all }
  function pop(text, x, y, look = '') {
    const e = make('b', look, text)
    e.style.left = `${cam[0] + x * cell}px`
    e.style.top = `${cam[1] + y * cell}px`
    e.addEventListener('animationend', () => e.remove())
    over.append(e)
    if (over.childElementCount > 24) over.firstChild.remove()
  }
  const LESSONS = touch
    ? ['left thumb: walk', 'right thumb: aim, let go to throw your head', 'tap to call it back. it bites on the way, too.', 'throw again the moment it lands: it burns.', '']
    : ['arrow keys to walk', 'space or click to throw your head', 'again to call it back. it bites on the way, too.', 'throw again the moment it lands: it burns.', 'x to dash through anything', '']
  // Each lesson stays until somebody has done it.
  const done = new Set()
  function teach(n) {
    if (done.has(n)) return
    done.add(n)
    let next = 0
    while (done.has(next)) next++
    if (next === taught) return
    taught = next
    hint.textContent = LESSONS[next] ?? ''
    hint.classList.add('new')
    setTimeout(() => hint.classList.remove('new'), 300)
  }
  hint.textContent = LESSONS[0]

  function hear(what, x, y, much) {
    const pan = Math.max(-0.7, Math.min(0.7, (x - W / 2) / W * 1.4))
    if (what === 4) sound.say(4, 0.9, 0.9 + Math.min(12, beat++) * 0.05, pan)
    else if (what === 3) sound.say(3, 0.6, 1 + much * 0.06, pan)
    else if (what === 13) sound.say(13, 1, 0.9 + Math.min(8, much) * 0.08, pan)
    else sound.say(what, what === 14 ? 0.5 : 1, 1, pan)
    if (what === 1 || what === 13) { teach(1); beat = 0 }
    if (what === 12) teach(2)
    if (what === 13) { teach(3); if (much > 2) pop(`hot x${much}`, x, y - 44, much > 5 ? 'loud' : 'big') }
    if (what === 23) pop('layout shift', x, y - 20, 'dim')
    if (what === 24) pop('out of memory', x, y - 20, 'loud')
    if (what === 9) teach(4)
    if (what === 4) pop(`+${much}`, x, y, much >= 60 ? 'big' : '')
    if (what === 2 && much >= 3) pop(['', '', '', 'three at once', 'four at once', 'five at once'][Math.min(5, much)], x, y - 30, 'loud')
    if (what === 5 && !much) pop('clang', x, y - 20, 'dim')
    if (what === 11 && tools & MOCK) pop('mocked', x, y - 10, 'dim')
    if (what === 17) pop(much ? 'a life' : 'state restored', x, y - 40, 'loud')
    if (what === 18) pop('still signed in', x, y - 40, 'loud')
    if (what === 19) pop('you accepted', x, y - 26, 'loud')
    if (what === 20) pop('rejected', x, y - 20, 'big')
    if (what === 22) pop('+2,000', x, y - 20, 'loud')
    if (what === 6) { box.classList.remove('hurt'); void box.offsetWidth; box.classList.add('hurt') }
    if (what === 10) setTimeout(won, 900)
    if (what === 7) setTimeout(lost, 1500)
  }

  function title(text) {
    const e = make('h2', 'title', text)
    e.addEventListener('animationend', () => e.remove())
    over.append(e)
  }
  // A click meant for the fight chooses nothing from a card that has just come up.
  let asked = 0
  card.addEventListener('click', (e) => { if (performance.now() - asked < 300) { e.stopPropagation(); e.preventDefault() } }, true)
  function ask(look, ...parts) {
    busy = true
    asked = look === 'pick' || look === 'end' ? performance.now() : 0
    keys.clear()
    moving = [0, 0]
    card.className = `card on ${look}`
    card.replaceChildren(...parts)
    const b = card.querySelector('button')
    if (b && !touch) b.focus()
    box.classList.add('asking')
  }
  const go = () => { busy = false; pressed = 0; before = 0; card.className = 'card'; card.replaceChildren(); box.classList.remove('asking'); box.focus({ preventScroll: true }) }
  const button = (text, act, look = '') => { const b = make('button', look, text); b.type = 'button'; b.onclick = act; return b }

  function enter(n) {
    room = n
    w.game_enter(handle, n, tools, hp)
    title(n % 8 === 7 ? ROOMS[7] : n > 7 ? `night ${(n >> 3) + 1}. it got worse.` : ROOMS[n])
    go()
  }
  function won() {
    if (over_) return
    if (room % 8 === 7) {
      hp = 3
      return sum('rejected.', button('go on, it gets worse', () => enter(room + 1)), button('back to the page', end, 'quiet'))
    }
    const left = TOOLS.filter(([bit]) => !(tools & bit))
    const some = []
    // The one that helps in the next room is always among them.
    const want = { 1: LAYOUT, 2: LAYOUT, 3: MOCK, 4: PERF, 5: CHECK, 6: TEST }[room + 1]
    const first = left.find(([bit]) => bit === want)
    if (first) some.push(first)
    while (some.length < Math.min(3, left.length)) { const t = left[(pick() * left.length) | 0]; if (!some.includes(t)) some.push(t) }
    if (!some.length) { hp = room % 8 === 6 ? 3 : Math.min(3, state().hp + 1); return enter(room + 1) }
    some.sort((a, b) => a[0] - b[0])
    // Everybody meets the banner in good health.
    hp = room % 8 === 6 ? 3 : Math.min(3, state().hp + 1)
    const row = make('div', 'tools')
    some.forEach(([bit, name, here, there], i) => {
      const b = button('', () => { tools |= bit; enter(room + 1) })
      b.dataset.key = i + 1
      b.append(make('strong', '', name), make('span', '', here), make('small', '', `in the browser: ${there}.`))
      row.append(b)
    })
    ask('pick', make('h2', '', 'take one'), row)
  }
  let dice = seed >>> 0
  const pick = () => { dice = (Math.imul(dice, 1664525) + 1013904223) >>> 0; return dice / 2 ** 32 }
  const dare = +(/^#beat=(\d{1,9})$/.exec(location.hash)?.[1] ?? 0)
  let dared = false
  // What a night came to, and what the real browser is called
  function sum(text, ...buttons) {
    const s = state(), best = kept.best
    kept.best = Math.max(best, s.score)
    const names = TOOLS.filter(([bit]) => tools & bit).map((t) => t[1])
    const real = make('p', 'real', names.length ? `${names.join(', ')}: real tools of a real browser.` : 'the browser is real, too.')
    real.append(make('code', '', 'brew install boredphilosopher96/tap/nosferatab'))
    const link = `${location.origin}${location.pathname}#beat=${s.score}`
    const tell = button('copy a dare for a friend', () => navigator.clipboard.writeText(link).then(() => { tell.textContent = 'copied. send it.' }, () => { tell.textContent = link }), 'quiet')
    const rank = s.room > 7 || s.clear && s.room === 7 ? 'nosferatu' : RANKS[room]
    ask('end', make('h2', '', text), make('p', 'sum', `${s.score.toLocaleString('en')} points`),
      make('p', '', `rank: ${rank}. ${dare ? s.score > dare ? 'you beat the dare. ' : `${(dare - s.score).toLocaleString('en')} short of the dare. ` : ''}${s.score > best && best ? 'your best night so far.' : `your best: ${Math.max(best, s.score).toLocaleString('en')}.`}`),
      buttons[0], tell, ...buttons.slice(1), real)
  }
  const lost = () => { if (!over_) sum('the sun is up', button('again', again), button('back to the page', end, 'quiet')) }
  function again() {
    dared = false
    shown = 0
    tools = 0
    hp = 3
    w.game_reset(handle, (pick() * 2 ** 31) | 0)
    enter(0)
  }
  function pause() {
    if (busy) return
    ask('hold', make('h2', '', 'paused'), button('go on', go), button('back to the page', end, 'quiet'))
  }
  // Some browsers let sound start only while a finger is down.
  box.addEventListener('pointerdown', () => { if (wants && !sound.on) sound.turn(true) })
  const hidden = () => { if (document.hidden) { pause(); sound.turn(false) } else if (wants) sound.turn(true) }
  document.addEventListener('visibilitychange', hidden)

  function end() {
    if (over_) return
    over_ = true
    cancelAnimationFrame(raf)
    removeEventListener('resize', fit)
    removeEventListener('keydown', key)
    removeEventListener('keyup', unkey)
    removeEventListener('blur', nokeys)
    document.removeEventListener('visibilitychange', hidden)
    sound.end()
    box.close()
    box.remove()
    w.game_close(handle)
    w.blood_free(pix, W * H * 4)
    w.blood_free(num, 4096)
    back?.focus?.({ preventScroll: true })
  }

  const step = (dt) => {
    let mx = moving[0], my = moving[1]
    for (const k of keys) { mx += MOVES[k][0]; my += MOVES[k][1] }
    if (mx || my) { still += dt; if (still > 0.5) teach(0) }
    const s = state()
    let aim
    if (mouse) aim = Math.atan2(sight[1] - (s.y - 14), sight[0] - s.x)
    else {
      // Without a mouse: where the thumb points, or else to whoever is nearest that way
      aim = aiming ?? (mx || my ? Math.atan2(my, mx) : step.aim ?? 0)
      if (aiming === null) { let near = 1e9; for (const f of foes()) { const d = Math.hypot(f.x - s.x, f.y - s.y); if (d < near && d < 210) { near = d; aim = Math.atan2(f.y - 6 - (s.y - 14), f.x - s.x) } } }
    }
    step.aim = aim
    w.game_step(handle, dt, mx, my, aim, mouse ? 0.05 : 0.4, pressed)
    if (pressed & 2 && ![...fingers.values()].some((f) => !f.left)) aiming = null
    pressed = 0
    const n = w.game_news(handle, num, 1000), a = f32(n).slice()
    for (let i = 0; i < n; i += 4) hear(a[i], a[i + 1], a[i + 2], a[i + 3])
  }
  function show() {
    const s = state()
    const room_ = [W * cell, H * cell], view = [innerWidth, innerHeight]
    for (const i of [0, 1]) {
      const at = i ? s.y * 0.75 + s.hy * 0.25 : s.x * 0.75 + s.hx * 0.25
      const want = room_[i] <= view[i] ? (view[i] - room_[i]) / (i && touch ? 3 : 2) : Math.max(view[i] - room_[i], Math.min(0, view[i] * (i && touch ? 0.42 : 0.5) - at * cell))
      cam[i] = still === 0 || Math.abs(want - cam[i]) > 400 ? want : cam[i] + (want - cam[i]) * 0.12
    }
    const j = calm ? 0 : s.shake * cell * 2.2
    canvas.style.transform = `translate(${Math.round(cam[0] + (Math.random() - 0.5) * j)}px, ${Math.round(cam[1] + (Math.random() - 0.5) * j)}px)`
    const at = busy ? [-1, 0] : mouse ? sight : aiming === null && touch ? [-1, 0] : [s.x + Math.cos(aiming ?? step.aim) * 110, s.y - 14 + Math.sin(aiming ?? step.aim) * 110]
    w.game_paint(handle, at[0], at[1], pix, W * H)
    paper.putImageData(new ImageData(new Uint8ClampedArray(w.memory.buffer, pix, W * H * 4), W, H), 0, 0)
    // The score runs after what it should be.
    shown += Math.ceil((s.score - shown) * 0.2)
    if (s.score < shown) shown = s.score
    score.textContent = shown.toLocaleString('en')
    const by = 1 + Math.floor(s.combo / 5)
    combo.textContent = by > 1 ? `x${by}` : ''
    if (hearts.childElementCount !== 3) for (let i = 0; i < 3; i++) hearts.append(make('i'))
    ;[...hearts.children].forEach((h, i) => h.classList.toggle('gone', i >= s.hp))
    hearts.setAttribute('aria-label', `${s.hp} of 3 lives`)
    dashing.classList.toggle('out', s.rest > 0)
    sound.heat(Math.min(1, s.n / 7), s.room % 8 === 7 && !s.clear)
    if (dare && !dared && s.score > dare) { dared = true; pop('dare beaten', s.x, s.y - 50, 'loud') }
  }
  function frame(now) {
    const dt = before ? Math.min(0.05, (now - before) / 1000) : 1 / 60
    before = now
    if (!busy) { const n = Math.max(1, Math.round(dt * 120)); for (let i = 0; i < n; i++) step(dt / n) }
    for (const k of up) keys.delete(k)
    up.clear()
    show()
    raf = requestAnimationFrame(frame)
  }
  if (quiet === undefined) {
    const start = (on) => () => { say(on); enter(0) }
    ask('start', make('h2', '', dare ? `beat ${dare.toLocaleString('en')}` : 'hunt the bugs'), make('p', '', touch ? 'left thumb walks. right thumb aims, and lets go to throw. a tap calls the head back.' : 'arrow keys walk. space throws your head at the nearest bug and calls it back. x dashes. or aim and click with the mouse.'),
      button('play with sound', start(true)), button('play without', start(false)), button('back to the page', end, 'quiet'))
  } else { say(!quiet); enter(0) }
  const it = { jump: (n, t) => { tools = t; enter(n) }, state, foes, step, show, end, press: (n) => { pressed |= n }, move: (x, y) => { moving = [x, y] }, look: (x, y) => { mouse = true; sight = [x, y] }, box, get busy() { return busy }, pickFirst: () => card.querySelector('button')?.click(), hear }
  if (clock) return it
  raf = requestAnimationFrame(frame)
  return it
}
