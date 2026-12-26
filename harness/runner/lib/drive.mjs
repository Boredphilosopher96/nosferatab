// Captures a page that needs more than loading: input after it, a dark color scheme, or print. The same
// code drives Chromium and the browser under test over the Chrome DevTools Protocol.
//
// A fixture lists its input in <script type="application/json" id="harness-steps">, as an array of:
//   { "hover": SELECTOR }        { "click": SELECTOR, "count": 2 }    { "down": SELECTOR }   { "up": true }
//   { "move": [X, Y] }           { "type": "text" }                   { "press": "Shift+Tab" }
//   { "wheel": [DX, DY], "over": SELECTOR }      { "until": "a script expression" }
// The pointer goes to the middle of the element, or to "at": [X, Y] from its corner. Every step waits
// until the page is at rest.
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { Input } from '../../wpt/lib/input.mjs';
import { FIXTURES, SNAPSHOT_SCRIPT } from './paths.mjs';

const KEYS = { Shift: 0xE008, Control: 0xE009, Alt: 0xE00A, Meta: 0xE03D, Enter: 0xE006, Tab: 0xE004, Escape: 0xE00C, Backspace: 0xE003,
  Delete: 0xE017, Space: 0x20, PageUp: 0xE00E, PageDown: 0xE00F, End: 0xE010, Home: 0xE011, ArrowLeft: 0xE012, ArrowUp: 0xE013,
  ArrowRight: 0xE014, ArrowDown: 0xE015 };
export function keysOf(press) {
  return press.split('+').map((k) => {
    if (KEYS[k]) return String.fromCharCode(KEYS[k]);
    if ([...k].length === 1) return k;
    throw new Error(`unknown key "${k}"`);
  }).join('');
}

const DOES = ['hover', 'click', 'down', 'up', 'move', 'type', 'press', 'wheel', 'until'];
export function parseSteps(html) {
  const script = html.match(/<script\s+type="application\/json"\s+id="harness-steps">([^]*?)<\/script>/);
  if (!script) return [];
  const steps = JSON.parse(script[1]);
  for (const s of steps) {
    if (DOES.filter((k) => k in s).length !== 1) throw new Error(`a step needs exactly one of ${DOES.join(', ')}: ${JSON.stringify(s)}`);
    if (s.press) keysOf(s.press);
  }
  return steps;
}

// As chromium.mjs has them for pages that only load.
const FEATURES = [['prefers-reduced-motion', 'no-preference'], ['forced-colors', 'none'], ['prefers-contrast', 'no-preference']];
const LOADED = `(async () => {
  const frame = () => new Promise((r) => requestAnimationFrame(r));
  while (document.documentElement.classList.contains('reftest-wait')) await frame();
  await document.fonts.ready;
  await Promise.all([...document.images].map((i) => i.decode().catch(() => {})));
  await frame(); await frame();
})()`;
// Smooth scrolling and transitions run on after the input that started them.
const AT_REST = `(async () => {
  const frame = () => new Promise((r) => requestAnimationFrame(r));
  await frame(); await frame();
  const scrolls = () => [scrollX, scrollY, ...[...document.querySelectorAll('*')].flatMap((e) => [e.scrollLeft, e.scrollTop])].join();
  let still = 0, last = scrolls();
  for (let n = 0; still < 6 && n < 300; n++) {
    await frame();
    const now = scrolls();
    const moving = document.getAnimations().some((a) => a.playState === 'running' && a.effect?.getComputedTiming().endTime !== Infinity);
    still = now === last && !moving ? still + 1 : 0;
    last = now;
  }
  if (still < 6) throw new Error('the page did not come to rest');
})()`;

async function act(page, input, mouse, step) {
  const place = async (selector) => {
    const box = await page.evaluate(`(() => {
      const e = document.querySelector(${JSON.stringify(selector)});
      if (!e) return null;
      const r = e.getBoundingClientRect();
      return [r.left, r.top, r.width, r.height];
    })()`);
    if (!box) throw new Error(`no element matches ${selector}`);
    const [dx, dy] = step.at ?? [box[2] / 2, box[3] / 2];
    return { x: box[0] + dx, y: box[1] + dy };
  };
  // A move names the button that is held, or Chromium takes captured pointers away.
  const move = async (to) => { Object.assign(mouse, to); await input.mouse('mouseMoved', mouse, { button: mouse.buttons ? 'left' : 'none' }); };
  if (step.hover) await move(await place(step.hover));
  else if (step.move) await move({ x: step.move[0], y: step.move[1] });
  else if (step.down) { await move(await place(step.down)); await input.press(mouse, 0); }
  else if (step.up) await input.release(mouse, 0);
  else if (step.click) {
    await move(await place(step.click));
    for (let i = 0; i < (step.count ?? 1); i++) { await input.press(mouse, 0); await input.release(mouse, 0); }
  } else if (step.type) await input.keys(step.type);
  else if (step.press) await input.keys(keysOf(step.press));
  else if (step.wheel) {
    if (step.over) await move(await place(step.over));
    await page.call('Input.dispatchMouseEvent', { type: 'mouseWheel', x: mouse.x, y: mouse.y, deltaX: step.wheel[0], deltaY: step.wheel[1] });
  } else {
    await page.evaluate(`(async () => {
      for (let n = 0; n < 600; n++) { if (${step.until}) return; await new Promise((r) => requestAnimationFrame(r)); }
      throw new Error('waited in vain for ' + ${JSON.stringify(step.until)});
    })()`);
  }
  await page.evaluate(AT_REST);
}

// Answers as Chromium.capture does: { png, snapshot, problems }.
export async function captureDriven(browser, c, { css, timeout = 20000 } = {}) {
  const page = await browser.page();
  const problems = [];
  let timer;
  const work = async () => {
    page.handlers['Runtime.exceptionThrown'] = ({ exceptionDetails: d }) => problems.push(d.exception?.description ?? d.text);
    page.handlers['Network.loadingFailed'] = (p) => problems.push(`load failed: ${p.errorText}`);
    await page.call('Network.enable');
    await page.call('Emulation.setDeviceMetricsOverride', { width: c.width, height: c.height, deviceScaleFactor: c.dpr, mobile: false });
    await page.call('Emulation.setEmulatedMedia', { media: c.media === 'print' ? 'print' : '',
      features: [['prefers-color-scheme', c.scheme ?? 'light'], ...FEATURES].map(([name, value]) => ({ name, value })) });
    // chromium.mjs says why a page comes first.
    await page.navigate(pathToFileURL(path.join(FIXTURES, '00-bench', 'blank.html')).href);
    await page.navigate(c.url);
    if (css) await page.evaluate(`document.documentElement.appendChild(document.createElement('style')).textContent = ${JSON.stringify(css)}; 0`);
    await page.evaluate(LOADED);
    const input = new Input(page);
    const mouse = input.pointer('mouse', 'mouse');
    for (const [i, step] of parseSteps(fs.readFileSync(c.file, 'utf8')).entries()) {
      try { await act(page, input, mouse, step); } catch (e) { throw new Error(`step ${i + 1}, ${JSON.stringify(step)}: ${e.message}`); }
    }
    const shot = await page.call('Page.captureScreenshot', { format: 'png' });
    return { png: Buffer.from(shot.data, 'base64'), snapshot: await page.evaluate(fs.readFileSync(SNAPSHOT_SCRIPT, 'utf8')), problems };
  };
  try {
    return await Promise.race([work(), new Promise((_, reject) => {
      timer = setTimeout(() => reject(new Error(`timed out after ${timeout} ms on ${c.url}`)), timeout);
    })]);
  } finally {
    clearTimeout(timer);
    await page.close();
  }
}
