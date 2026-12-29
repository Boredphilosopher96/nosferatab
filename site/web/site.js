// Puts the blood-ui scenes of ../src into the page. Without it the page still reads.
import { EV, ROLE, A11Y_ACT, A11Y_FLAG } from './host/abi.js'
import { renderer } from './host/render.js'
import { openWindow } from './host/window.js'
import { pictures } from './pictures.js'

// These scenes are small, so blood-ui draws them on a 2D canvas, and no visitor pays for five GPU devices.
Object.defineProperty(navigator, 'gpu', { value: undefined, configurable: true })

const SCENE = { mirror: 0, code: 1 }
const FIELD = { scene: 0, split: 5, copies: 6, copied: 7 }
const still = matchMedia('(prefers-reduced-motion: reduce)').matches
const $ = (selector, from = document) => from.querySelector(selector)

async function scene(module, box, changed = () => {}) {
  const canvas = () => box.appendChild(Object.assign(document.createElement('canvas'), { ariaHidden: 'true' }))
  const back = canvas(), text = canvas()
  const [, draw] = await renderer(back, console.error)
  const canvases = box.getElementsByTagName('canvas')
  const ui = await openWindow(module, box.clientWidth || 1, box.clientHeight || 1, still)
  ui.set(FIELD.scene, SCENE[box.dataset.scene])
  const ink = text.getContext('2d')
  const buttons = new Map()
  let w = 0, h = 0, scale = 1, waiting = 0, timer = 0

  function step(type = 0, a = 0, b = 0) {
    const frame = ui.step(performance.now(), type, 0, a, b)
    draw(frame, w, h, scale, { baseInk: ink })
    name(frame.controls)
    clearTimeout(timer)
    if (frame.wakeup.kind === 'now') later()
    else if (frame.wakeup.kind === 'at') timer = setTimeout(later, Math.max(0, frame.wakeup.deadline - performance.now()))
    changed(ui)
  }
  function later() {
    waiting ||= requestAnimationFrame(() => { waiting = 0; step() })
  }
  // A real button lies over each one that blood-ui draws, for keyboards and screen readers.
  function name(controls) {
    const seen = new Set()
    for (const c of controls) {
      if (c.role !== ROLE.button || !c.name) continue
      seen.add(c.id)
      let b = buttons.get(c.id)
      if (!b) {
        b = box.appendChild(document.createElement('button'))
        b.type = 'button'
        b.addEventListener('click', (e) => { if (e.detail === 0) step2(c.id) })
        buttons.set(c.id, b)
      }
      if (b.ariaLabel !== c.name) b.ariaLabel = c.name
      if (c.name !== 'Copy' && c.name !== 'Copied') b.ariaPressed = String(!!(c.flags & A11Y_FLAG.checked))
      const [x, y, bw, bh] = c.rect
      b.style.cssText = `left:${x}px;top:${y}px;width:${bw}px;height:${bh}px`
    }
    for (const [id, b] of buttons) if (!seen.has(id)) { b.remove(); buttons.delete(id) }
  }
  function step2(id) {
    const frame = ui.step(performance.now(), EV.a11yAction, A11Y_ACT.press, Number(BigInt.asIntN(32, id)), Number(BigInt.asIntN(32, id >> 32n)))
    if (frame) step()
  }

  const at = (e) => {
    const r = box.getBoundingClientRect()
    return [Math.round((e.clientX - r.left) * 16), Math.round((e.clientY - r.top) * 16)]
  }
  if (box.ariaHidden !== 'true') {
    let held = false
    box.addEventListener('pointerdown', (e) => {
      if (e.button || !e.isPrimary) return
      held = true
      box.setPointerCapture(e.pointerId)
      step(EV.down, ...at(e))
    })
    box.addEventListener('pointermove', (e) => step(EV.move, ...at(e)))
    box.addEventListener('pointerup', (e) => { if (held) step(EV.up, ...at(e)); held = false })
    box.addEventListener('pointercancel', () => { held = false; step(EV.blur) })
    box.addEventListener('pointerleave', () => { if (!held) step(EV.move, -16, -16) })
  }
  const resize = () => {
    const [nw, nh, ns] = [box.clientWidth, box.clientHeight, Math.min(devicePixelRatio || 1, 2)]
    if (!nw || !nh || (nw === w && nh === h && ns === scale)) return
    ;[w, h, scale] = [nw, nh, ns]
    for (const c of canvases) { c.width = Math.round(w * scale); c.height = Math.round(h * scale) }
    step(EV.resize, w * 16, h * 16)
  }
  new ResizeObserver(resize).observe(box)
  addEventListener('resize', resize)
  resize()
  return { set(field, value) { ui.set(field, value); later() }, ui }
}

// The film opens over the page and loads only then. Without this, or in a new tab, the link leads to the file.
$('.watch').addEventListener('click', (e) => {
  if (e.metaKey || e.ctrlKey || e.shiftKey || e.altKey) return
  e.preventDefault()
  const box = document.body.appendChild(Object.assign(document.createElement('dialog'), { className: 'cinema', ariaLabel: 'The film' }))
  const film = Object.assign(document.createElement('video'), { src: e.currentTarget.href, poster: 'film.png', controls: true, playsInline: true })
  const shut = Object.assign(document.createElement('button'), { type: 'button', ariaLabel: 'Close the film' })
  shut.addEventListener('click', () => box.close())
  // An empty video stops loading.
  box.addEventListener('close', () => { film.removeAttribute('src'); film.load(); box.remove() })
  box.append(film, shut)
  box.showModal()
  film.focus()
  film.play().catch(() => {})
})

// The game loads when somebody wants to play it, and the page's own pictures stand still meanwhile.
if (window.HTMLDialogElement && window.WebAssembly) {
  $('.hunt').hidden = false
  // A friend's dare leads to the game, but doesn't open it.
  if (/^#beat=\d/.test(location.hash)) requestAnimationFrame(() => $('.hunt').scrollIntoView({ block: 'center', behavior: 'instant' }))
  let opening = false
  const why = document.createElement('p')
  why.className = 'why'
  why.setAttribute('role', 'alert')
  for (const b of document.querySelectorAll('.play')) {
    const words = b.textContent
    b.hidden = false
    b.addEventListener('click', async () => {
      if (opening) return
      opening = true
      why.remove()
      b.textContent = 'one moment'
      try {
        const { play } = await import('./game.js')
        await play()
        b.textContent = words
      } catch (e) {
        console.error(e)
        b.textContent = 'try again'
        why.textContent = `the game didn't load. ${e.message}`
        document.body.append(why)
      }
      opening = false
    })
  }
}

async function start() {
  const [module] = await Promise.all([
    WebAssembly.compileStreaming(fetch('site.wasm')),
    document.fonts.load('400 14px "Geist Mono"'),
  ])
  document.documentElement.classList.add('ready')
  const box = (name) => $(`[data-scene=${name}]`)

  const { night } = await pictures(module, still)
  const mirror = box('mirror'), figure = $('#mirror')
  Object.assign(mirror, { role: 'slider', tabIndex: 0, ariaLabel: 'How much of the page Chromium drew', ariaValueMin: '0', ariaValueMax: '100' })
  // The head runs after the slider or the pointer. Thrown, it flies on, spins, and bounces off the edges.
  let told = 50, want = 50, at = 50, speed = 0, turn = 0, thrown = false, last = 0
  const chase = () => { if (still) { at = want; speed = 0; show() } else last ||= requestAnimationFrame((now) => { last = now; run(now) }) && 1 }
  const show = () => { figure.parentElement.style.setProperty('--at', at.toFixed(2)); figure.style.setProperty('--turn', `${turn.toFixed(1)}deg`) }
  const run = (now) => {
    const dt = Math.min(0.04, Math.max(0.001, (now - last) / 1000))
    last = now
    if (thrown) {
      at += speed * dt
      turn += speed * dt * 5
      speed *= Math.exp(-dt * 0.9)
      if (at < 0 || at > 100) {
        figure.animate([{ translate: `${speed * 0.05}px` }, { translate: `${speed * -0.02}px` }, { translate: '0' }], { duration: 260 })
        at = Math.max(0, Math.min(100, at))
        speed *= -0.75
      }
      if (Math.abs(speed) < 12) { thrown = false; want = Math.round(at); turn = ((turn + 180) % 360 + 360) % 360 - 180 }
      told = Math.round(at)
      split?.set(FIELD.split, told)
    } else {
      speed += ((want - at) * 420 - speed * 34) * dt
      at += speed * dt
      turn += (Math.max(-35, Math.min(35, speed * 0.12)) - turn) * (1 - Math.exp(-dt * 12))
    }
    show()
    if (thrown || Math.abs(want - at) > 0.02 || Math.abs(speed) > 0.5 || Math.abs(turn) > 0.5) requestAnimationFrame(run)
    else { at = want; turn = speed = last = 0; show() }
  }
  let split
  split = await scene(module, mirror, (ui) => {
    const n = ui.get(FIELD.split)
    mirror.ariaValueNow = String(n)
    if (n === told) return
    told = want = n
    thrown = false
    chase()
  })
  let touched = false
  mirror.addEventListener('keydown', (e) => {
    const by = { ArrowLeft: -5, ArrowDown: -5, ArrowRight: 5, ArrowUp: 5 }[e.key]
    if (!by) return
    touched = true
    e.preventDefault()
    split.set(FIELD.split, split.ui.get(FIELD.split) + by)
  })

  // The picture can be dragged as well as the slider under it.
  const pull = (e) => {
    const r = figure.getBoundingClientRect()
    touched = true
    thrown = false
    want = Math.min(100, Math.max(0, (e.clientX - r.left) / r.width * 100))
    told = Math.round(want)
    split.set(FIELD.split, told)
    chase()
  }
  // A magnifier stands over the pointer: left of it Chromium's pixels, right of it ours.
  const lens = figure.appendChild(Object.assign(document.createElement('span'), { className: 'lens', innerHTML: '<i></i><i></i>' })), LARGE = innerWidth > 760 ? 3 : 2
  const halves = [...lens.children].map((e, i) => {
    const img = figure.querySelectorAll('img')[i]
    e.style.cssText = `background-image:url(${img.getAttribute('src')});background-size:${1920 * LARGE}px ${1320 * LARGE}px`
    return [e, i]
  })
  const magnify = (e) => {
    const r = figure.getBoundingClientRect(), size = lens.offsetWidth, [x, y] = [e.clientX - r.left, e.clientY - r.top]
    const inside = x > 0 && x < r.width && y > 0 && y < r.height
    figure.classList.toggle('near', inside)
    if (!inside) return
    // A finger would hide what it points at.
    const lift = e.pointerType === 'mouse' ? 0 : size * 0.75
    lens.style.transform = `translate(${x - size / 2}px,${y - size / 2 - lift}px)`
    // Near an edge it shows what is next to it, never nothing.
    const at = (v, long) => Math.max(size / 2 / LARGE, Math.min(long - size / 2 / LARGE, Math.round(v * long))) * LARGE
    for (const [half, i] of halves) half.style.backgroundPosition = `${size / 2 * (1 - i) - at(x / r.width, 1920)}px ${size / 2 - at(y / r.height, 1320)}px`
  }
  let pace = 0, was = null
  figure.addEventListener('pointerdown', (e) => { if (!e.button) { pace = 0; was = null; figure.setPointerCapture(e.pointerId); pull(e); magnify(e) } })
  figure.addEventListener('pointermove', (e) => {
    const holds = figure.hasPointerCapture(e.pointerId)
    if (holds) {
      if (was) { const dt = Math.max(1, e.timeStamp - was[1]) / 1000; pace += ((e.clientX - was[0]) / figure.offsetWidth * 100 / dt - pace) * Math.min(1, dt * 30) }
      was = [e.clientX, e.timeStamp]
      pull(e)
    }
    if (holds || (e.pointerType === 'mouse' && !thrown)) magnify(e)
  })
  for (const type of ['pointerleave', 'pointercancel']) figure.addEventListener(type, () => figure.classList.remove('near'))
  figure.addEventListener('pointerup', (e) => {
    const throws = !still && was && e.timeStamp - was[1] < 90 && Math.abs(pace) > 70
    if (throws) { thrown = true; speed = Math.max(-900, Math.min(900, pace)); chase() }
    if (throws || e.pointerType !== 'mouse') figure.classList.remove('near')
  })
  mirror.addEventListener('pointerdown', () => { touched = true })
  // It moves once by itself, so nobody takes it for two pictures.
  if (!still) new IntersectionObserver(([e], me) => {
    if (!e.isIntersecting) return
    me.disconnect()
    const began = performance.now()
    const move = (now) => {
      const t = Math.min(1, (now - began) / 2600)
      if (touched) return
      split.set(FIELD.split, Math.round(50 + Math.sin(t * Math.PI * 2) * 34 * (1 - t * 0.4)))
      if (t < 1) requestAnimationFrame(move)
    }
    requestAnimationFrame(move)
  }, { threshold: 0.7 }).observe(figure)

  let copies = 0
  const code = await scene(module, box('code'), (ui) => {
    if (ui.get(FIELD.copies) === copies) return
    copies = ui.get(FIELD.copies)
    night.fall()
    if (still) setTimeout(() => code.set(FIELD.copied, 0), 3000)
  })
  // Safari lets a page write to the clipboard in a click, but not surely in what blood-ui listens to.
  box('code').addEventListener('click', () => navigator.clipboard?.writeText($('.coffin pre').textContent).catch(console.error))
  night.over = () => code.set(FIELD.copied, 0)
}
start().catch((error) => {
  document.documentElement.classList.remove('js', 'flight')
  console.error(error)
})
