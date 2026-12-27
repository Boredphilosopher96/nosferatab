// What testdriver.js asks for: clicks, keys, sequences of actions as WebDriver defines them, cookies, permissions.

// WebDriver's code points for keys without a character: key, code, key code, modifier bit, location.
const KEYS = new Map(Object.entries({
  E001: ['Cancel', '', 3], E002: ['Help', 'Help', 47], E003: ['Backspace', 'Backspace', 8], E004: ['Tab', 'Tab', 9],
  E005: ['Clear', '', 12], E006: ['Enter', 'Enter', 13], E007: ['Enter', 'Enter', 13], E008: ['Shift', 'ShiftLeft', 16, 8, 1],
  E009: ['Control', 'ControlLeft', 17, 2, 1], E00A: ['Alt', 'AltLeft', 18, 1, 1], E00B: ['Pause', 'Pause', 19],
  E00C: ['Escape', 'Escape', 27], E00D: [' ', 'Space', 32], E00E: ['PageUp', 'PageUp', 33], E00F: ['PageDown', 'PageDown', 34],
  E010: ['End', 'End', 35], E011: ['Home', 'Home', 36], E012: ['ArrowLeft', 'ArrowLeft', 37], E013: ['ArrowUp', 'ArrowUp', 38],
  E014: ['ArrowRight', 'ArrowRight', 39], E015: ['ArrowDown', 'ArrowDown', 40], E016: ['Insert', 'Insert', 45],
  E017: ['Delete', 'Delete', 46], E03D: ['Meta', 'MetaLeft', 91, 4, 1], E050: ['Shift', 'ShiftRight', 16, 8, 2],
  E051: ['Control', 'ControlRight', 17, 2, 2], E052: ['Alt', 'AltRight', 18, 1, 2], E053: ['Meta', 'MetaRight', 92, 4, 2],
  ...Object.fromEntries(Array.from({ length: 12 }, (_, i) => [(0xE031 + i).toString(16).toUpperCase(), [`F${i + 1}`, `F${i + 1}`, 112 + i]])),
}).map(([k, v]) => [String.fromCharCode(parseInt(k, 16)), v]));
const SIGNS = { ';': ['Semicolon', 186], '=': ['Equal', 187], ',': ['Comma', 188], '-': ['Minus', 189], '.': ['Period', 190],
  '/': ['Slash', 191], '`': ['Backquote', 192], '[': ['BracketLeft', 219], '\\': ['Backslash', 220], ']': ['BracketRight', 221], "'": ['Quote', 222] };
const SHIFTED = Object.fromEntries([...'~!@#$%^&*()_+{}|:"<>?'].map((c, i) => [c, '`1234567890-=[]\\;\',./'[i]]));

function describeKey(c) {
  const special = KEYS.get(c);
  if (special) {
    const [key, code, keyCode, bit = 0, location = 0] = special;
    return { key, code, keyCode, bit, location, text: key === 'Enter' ? '\r' : key === ' ' ? ' ' : undefined };
  }
  if (c === '\n' || c === '\r') return describeKey('\uE006');
  if (c === '\t') return describeKey('\uE004');
  const plain = SHIFTED[c] ?? c.toLowerCase();
  let code = '', keyCode = 0;
  if (/^[a-z]$/.test(plain)) { code = `Key${plain.toUpperCase()}`; keyCode = plain.toUpperCase().charCodeAt(0); }
  else if (/^[0-9]$/.test(plain)) { code = `Digit${plain}`; keyCode = plain.charCodeAt(0); }
  else if (plain === ' ') { code = 'Space'; keyCode = 32; }
  else if (SIGNS[plain]) [code, keyCode] = SIGNS[plain];
  return { key: c, code, keyCode, bit: 0, location: 0, text: c };
}

const BUTTONS = ['left', 'middle', 'right', 'back', 'forward'];
const BITS = [1, 4, 2, 8, 16];

export class Input {
  constructor(page) { Object.assign(this, { page, modifiers: 0, pointers: new Map(), held: new Set() }); }

  async run({ method, args }) {
    switch (method) {
      case 'click': return this.click(args);
      case 'keys': return this.keys(args.keys);
      case 'actions': return this.actions(args.sources);
      case 'deleteCookies': return this.page.call('Network.clearBrowserCookies');
      case 'cookies': return (await this.page.call('Network.getCookies', { urls: [args.url] })).cookies;
      case 'permission': {
        return this.page.browser.send('Browser.setPermission', { origin: args.origin, browserContextId: this.page.contextId,
          permission: args.descriptor, setting: args.state });
      }
      case 'computed': {
        const { result } = await this.page.call('Runtime.evaluate', { expression: `window.__wptAsked[${Number(args.index)}]` });
        const { nodes } = await this.page.call('Accessibility.getPartialAXTree', { objectId: result.objectId, fetchRelatives: false });
        return nodes[0]?.[args.field]?.value ?? '';
      }
      case 'resize': return this.page.call('Emulation.setDeviceMetricsOverride',
        { width: args.width ?? 800, height: args.height ?? 600, deviceScaleFactor: 1, mobile: false });
      default: throw new Error(`${method} is not supported by the runner`);
    }
  }

  mouse(type, p, more = {}) {
    return this.page.call('Input.dispatchMouseEvent', { type, x: p.x, y: p.y, modifiers: this.modifiers, buttons: p.buttons,
      button: 'none', pointerType: p.kind === 'pen' ? 'pen' : 'mouse', ...more });
  }

  async click({ x, y }) {
    const p = this.pointer('click', 'mouse');
    Object.assign(p, { x, y });
    await this.mouse('mouseMoved', p);
    await this.press(p, 0);
    await this.release(p, 0);
  }

  pointer(id, kind) {
    if (!this.pointers.has(id)) this.pointers.set(id, { x: 0, y: 0, buttons: 0, kind, count: 0, touch: this.pointers.size });
    return this.pointers.get(id);
  }

  press(p, button) {
    // A second press soon after the first at the same place is a double click.
    const now = Date.now(), again = p.last && p.last.button === button && now - p.last.at < 500
      && Math.abs(p.last.x - p.x) < 5 && Math.abs(p.last.y - p.y) < 5;
    p.count = again ? p.count + 1 : 1;
    p.last = { button, at: now, x: p.x, y: p.y };
    p.buttons |= BITS[button];
    return this.mouse('mousePressed', p, { button: BUTTONS[button], clickCount: p.count });
  }

  release(p, button) {
    p.buttons &= ~BITS[button];
    return this.mouse('mouseReleased', p, { button: BUTTONS[button], clickCount: p.count });
  }

  touch(type) {
    const touchPoints = [...this.pointers.values()].filter((p) => p.kind === 'touch' && p.buttons)
      .map((p) => ({ x: p.x, y: p.y, id: p.touch, radiusX: 1, radiusY: 1, force: 0.5 }));
    return this.page.call('Input.dispatchTouchEvent', { type, touchPoints, modifiers: this.modifiers });
  }

  async key(c, down) {
    const k = describeKey(c);
    if (k.bit) this.modifiers = down ? this.modifiers | k.bit : this.modifiers & ~k.bit;
    const text = down && !(this.modifiers & 7) ? k.text : undefined;
    const repeat = down && this.held.has(c);
    if (down) this.held.add(c); else this.held.delete(c);
    await this.page.call('Input.dispatchKeyEvent', { type: down ? (text ? 'keyDown' : 'rawKeyDown') : 'keyUp', key: k.key, code: k.code,
      windowsVirtualKeyCode: k.keyCode, nativeVirtualKeyCode: k.keyCode, modifiers: this.modifiers, location: k.location, text, unmodifiedText: text, autoRepeat: repeat });
  }

  async keys(text) {
    const sticky = [];
    for (const c of text) {
      if (c === '\uE000') { for (const k of sticky.splice(0)) await this.key(k, false); continue; }
      await this.key(c, true);
      if (KEYS.get(c)?.[3]) sticky.push(c); else await this.key(c, false);
    }
    for (const k of sticky) await this.key(k, false);
  }

  async actions(sources) {
    const ticks = Math.max(0, ...sources.map((s) => s.actions.length));
    const undo = [];
    for (let t = 0; t < ticks; t++) {
      const start = Date.now();
      let wait = 0;
      for (const s of sources) {
        const a = s.actions[t];
        if (!a) continue;
        wait = Math.max(wait, a.duration ?? 0);
        if (a.type === 'pause') continue;
        if (s.type === 'key') {
          await this.key(a.value, a.type === 'keyDown');
          if (a.type === 'keyDown') undo.push(() => this.held.has(a.value) && this.key(a.value, false));
        } else if (s.type === 'wheel') {
          await this.page.call('Input.dispatchMouseEvent', { type: 'mouseWheel', x: a.x, y: a.y, deltaX: a.deltaX, deltaY: a.deltaY, modifiers: this.modifiers });
        } else if (s.type === 'pointer') {
          const p = this.pointer(s.id, s.parameters?.pointerType ?? 'mouse');
          await this.point(p, a);
          if (a.type === 'pointerDown') undo.push(() => p.buttons && this.point(p, { type: 'pointerUp', button: a.button }));
        }
      }
      const left = wait - (Date.now() - start);
      if (left > 0) await new Promise((r) => setTimeout(r, left));
    }
    for (const u of undo.reverse()) await u();
  }

  async point(p, a) {
    const button = a.button ?? 0;
    if (a.type === 'pointerMove') {
      const from = a.origin === 'pointer' ? p : { x: 0, y: 0 };
      p.x = from.x + a.x; p.y = from.y + a.y;
      if (p.kind === 'touch') { if (p.buttons) await this.touch('touchMove'); }
      else await this.mouse('mouseMoved', p, { button: BUTTONS[BITS.findIndex((b) => p.buttons & b)] ?? 'none' });
    } else if (a.type === 'pointerDown') {
      if (p.kind === 'touch') { p.buttons = 1; await this.touch('touchStart'); } else await this.press(p, button);
    } else if (a.type === 'pointerUp') {
      if (p.kind === 'touch') { p.buttons = 0; await this.touch('touchEnd'); } else await this.release(p, button);
    }
  }
}
