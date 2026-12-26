// The Chromium that every recorded answer comes from: the one of harness/chromium.json, which this
// downloads when needed. Playwright brings an older one along, so nothing here starts that.
// `CHROMIUM` names another program, to compare two of them.
const { chromium } = require('playwright');

exports.launch = async (options = {}) => {
  const { fetchChromium, PIN } = await import('../harness/runner/lib/chromium.mjs');
  const executablePath = process.env.CHROMIUM || await fetchChromium('chrome-headless-shell');
  const browser = await chromium.launch({ ...options, executablePath });
  if (!process.env.CHROMIUM && browser.version() !== PIN.version) throw new Error(`this is Chromium ${browser.version()}, not ${PIN.version}`);
  return browser;
};
