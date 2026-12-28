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

async function start() {
  const [module] = await Promise.all([
    WebAssembly.compileStreaming(fetch('site.wasm')),
    document.fonts.load('400 14px "Geist Mono"'),
  ])
  document.documentElement.classList.add('js')
  const box = (name) => $(`[data-scene=${name}]`)

  await pictures(module, still)

  const mirror = box('mirror'), figure = $('#mirror')
  Object.assign(mirror, { role: 'slider', tabIndex: 0, ariaLabel: 'How much of the page Chromium drew', ariaValueMin: '0', ariaValueMax: '100' })
  const split = await scene(module, mirror, (ui) => {
    const n = ui.get(FIELD.split)
    figure.parentElement.style.setProperty('--at', n)
    mirror.ariaValueNow = String(n)
  })
  mirror.addEventListener('keydown', (e) => {
    const by = { ArrowLeft: -5, ArrowDown: -5, ArrowRight: 5, ArrowUp: 5 }[e.key]
    if (!by) return
    e.preventDefault()
    split.set(FIELD.split, split.ui.get(FIELD.split) + by)
  })

  // The picture can be dragged as well as the slider under it.
  const pull = (e) => {
    const r = figure.getBoundingClientRect()
    split.set(FIELD.split, Math.min(100, Math.max(0, Math.round((e.clientX - r.left) / r.width * 100))))
  }
  figure.addEventListener('pointerdown', (e) => { if (!e.button) { figure.setPointerCapture(e.pointerId); pull(e) } })
  figure.addEventListener('pointermove', (e) => { if (figure.hasPointerCapture(e.pointerId)) pull(e) })

  let copies = 0
  await scene(module, box('code'), (ui) => {
    if (ui.get(FIELD.copies) === copies) return
    copies = ui.get(FIELD.copies)
    navigator.clipboard?.writeText($('.coffin code').textContent)
  })
}
start().catch((error) => {
  document.documentElement.classList.remove('js')
  console.error(error)
})
