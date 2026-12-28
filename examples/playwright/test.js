// The second way: connect to a `nosferatab serve` that is already running.
import { test as base, chromium } from '@playwright/test';

export { expect } from '@playwright/test';

export const test = !process.env.CDP_URL ? base : base.extend({
  browser: [async ({}, use) => {
    const browser = await chromium.connectOverCDP(process.env.CDP_URL);
    await use(browser);
    await browser.close();
  }, { scope: 'worker' }],
});
