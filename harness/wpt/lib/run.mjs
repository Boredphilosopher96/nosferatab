// Runs tests in one browser, many at once, each with limits on time and memory.
import { decodePng } from '../../runner/lib/png.mjs';
import { Browser } from './browser.mjs';
import { Input } from './input.mjs';
import { fuzzyFor, originFor } from './wpt.mjs';

const SUBTEST = ['PASS', 'FAIL', 'TIMEOUT', 'NOTRUN', 'PRECONDITION_FAILED'];
const HARNESS = ['OK', 'ERROR', 'TIMEOUT', 'PRECONDITION_FAILED'];

const SETTLE = `(async () => {
  const frame = () => new Promise((r) => requestAnimationFrame(r));
  const root = document.documentElement;
  await document.fonts?.ready;
  await frame(); await frame();
  if (root?.classList.contains('reftest-wait')) {
    root.dispatchEvent(new Event('TestRendered', { bubbles: true }));
    while (root.classList.contains('reftest-wait')) await frame();
    await frame(); await frame();
  }
  return 1;
})()`;

class Stopped extends Error {}

export class Runner {
  // options: exe (Nosferatab's path, or null for Chromium), origin, secure (that of secure tests, if it is another),
  // jobs, seconds (per ordinary test), long (how many times that a long one gets), memory in MB.
  constructor(options) { Object.assign(this, options, { pictures: new Map() }); }

  async all(tests, done) {
    let next = 0;
    const worker = async () => {
      let browser = null;
      while (next < tests.length) {
        const test = tests[next++], start = performance.now();
        let result;
        // Every page gets a Nosferatab of its own, so that a crash is one test's, and a start is cheap.
        // A Chromium keeps its page, because a new one is slow. What doesn't pass there gets a new one.
        for (let attempt = 0; attempt < (this.exe ? 1 : 2); attempt++) {
          if (attempt && browser) { await this.closePage(browser); }
          browser ??= await this.start();
          result = await this.one(browser, test);
          if (this.exe || ['CRASH', 'TIMEOUT', 'ERROR'].includes(result.status)) { await browser.kill(); browser = null; }
          if (['OK', 'PASS'].includes(result.status) && !Object.values(result.tests ?? {}).some((x) => x !== 'PASS')) break;
        }
        result.ms = Math.round(performance.now() - start);
        done(test, result);
      }
      await browser?.kill();
    };
    await Promise.all(Array.from({ length: Math.min(this.jobs, tests.length) }, worker));
  }

  start() { return this.exe ? Browser.nosferatab(this.exe, this.memory) : Browser.chromium(); }

  async one(browser, test) {
    let page, timer;
    const limit = this.seconds * (test.long ? this.long : 1) * 1000 * (test.type === 'reftest' ? 1.5 : 1);
    const stop = new Promise((_, reject) => { timer = setTimeout(() => reject(new Stopped()), limit); });
    stop.catch(() => {});
    try {
      page = browser.kept ??= await Promise.race([browser.page(), stop]);
      const work = this[test.type](page, test);
      work.catch(() => {});
      return await Promise.race([work, stop]);
    } catch (e) {
      if (browser.dead) return { status: 'CRASH', message: `${browser.dead}\n${browser.log}`.trim().slice(-1200) };
      if (!(e instanceof Stopped)) return { status: 'ERROR', message: String(e.message).slice(0, 500) };
      const partial = test.type === 'testharness' && page && await Promise.race([
        page.evaluate('window.__wptResult ?? window.__wptPartial?.()').catch(() => null), new Promise((r) => setTimeout(r, 300, 'busy'))]);
      if (partial === 'busy') return { status: 'TIMEOUT', message: 'the page does not answer' };
      return partial ? { ...unpack(partial), status: 'TIMEOUT' } : { status: 'TIMEOUT', message: 'no results' };
    } finally {
      clearTimeout(timer);
    }
  }

  async closePage(browser) {
    const page = browser.kept;
    browser.kept = null;
    if (page && !browser.dead) await Promise.race([page.close(), new Promise((r) => setTimeout(r, 2000))]);
  }

  // Performs the input that a test asks for. Answers with what it reports.
  drive(page) {
    const input = new Input(page);
    let queue = Promise.resolve();
    return new Promise((resolve) => {
      page.handlers['Runtime.bindingCalled'] = ({ name, payload, executionContextId }) => {
        if (name === '__wptReport') return resolve(payload);
        const ask = JSON.parse(payload);
        queue = queue.then(async () => {
          let error = null, value = null;
          try { value = await input.run(ask) ?? null; } catch (e) { error = String(e.message); }
          if (error && page.browser.dead) return;
          await page.evaluate(`window.__wptDriverReply(${ask.id}, ${JSON.stringify(error)}, ${JSON.stringify(value)})`, executionContextId).catch(() => {});
        });
      };
    });
  }

  async testharness(page, test) {
    const report = this.drive(page);
    await this.bind(page);
    page.navigate(originFor(test.url, this) + test.url).catch(() => {});
    return unpack(await report);
  }

  async bind(page) {
    page.bound ??= await Promise.all([page.call('Runtime.addBinding', { name: '__wptReport' }), page.call('Runtime.addBinding', { name: '__wptDriver' })]);
  }

  async picture(page, url) {
    await page.navigate(url.startsWith('about:') ? url : originFor(url, this) + url);
    await page.evaluate(SETTLE);
    return Buffer.from((await page.call('Page.captureScreenshot', { format: 'png' })).data, 'base64');
  }

  async crashtest(page, test) {
    await this.picture(page, test.url);
    return { status: 'PASS' };
  }

  async reftest(page, test) {
    // Some open something first, by a click.
    this.drive(page);
    await this.bind(page);
    const mine = await this.picture(page, test.url);
    let match = null, differ = null;
    for (const [ref, relation] of test.refs) {
      const known = this.pictures.get(ref);
      const other = known ?? await this.picture(page, ref);
      if (!known) this.pictures.set(ref, other);
      const [channel, pixels, same] = compare(mine, other, fuzzyFor(test, ref));
      const what = `${pixels} pixels differ by up to ${channel} from ${ref}`;
      if (relation === '==') { if (match?.ok !== true) match = { ok: same, what }; }
      else if (same) differ = `the picture equals ${ref} and must not`;
    }
    if (match && !match.ok) return { status: 'FAIL', message: match.what };
    if (differ) return { status: 'FAIL', message: differ };
    return { status: 'PASS' };
  }
}

// The server takes other ports in each run, and some tests are named after an address.
export const withoutPorts = (text) => text.replace(/(web-platform\.test):\d+/g, '$1');

function unpack(text) {
  const { status, message, tests } = JSON.parse(text), out = {}, why = {};
  for (const [named, state, reason] of tests) {
    const name = withoutPorts(named);
    let key = name;
    for (let i = 2; key in out; i++) key = `${name} #${i}`;
    out[key] = SUBTEST[state] ?? 'NOTRUN';
    if (reason) why[key] = reason;
  }
  return { status: HARNESS[status], message: message ?? undefined, tests: out, why };
}

// [largest difference of a channel, pixels that differ, whether the limits allow that]
export function compare(a, b, [[lowChannel, highChannel], [lowPixels, highPixels]]) {
  if (a.equals(b)) return [0, 0, lowChannel === 0 || lowPixels === 0];
  const x = decodePng(a), y = decodePng(b);
  if (x.width !== y.width || x.height !== y.height) return [255, x.width * x.height, false];
  let channel = 0, pixels = 0;
  for (let i = 0; i < x.data.length; i += 4) {
    const d = Math.max(Math.abs(x.data[i] - y.data[i]), Math.abs(x.data[i + 1] - y.data[i + 1]), Math.abs(x.data[i + 2] - y.data[i + 2]));
    if (d) { pixels++; if (d > channel) channel = d; }
  }
  return [channel, pixels, (channel >= lowChannel && channel <= highChannel && pixels >= lowPixels && pixels <= highPixels) || (pixels === 0 && (lowPixels === 0 || lowChannel === 0))];
}
