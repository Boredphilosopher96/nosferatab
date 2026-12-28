import { expect, test } from '@playwright/test'

test('only here', async ({ page }) => {
  await page.setContent('<p>1')
  expect(process.env.NOSFERATAB_CHROMIUM).toBeTruthy()
})

test('everywhere', async ({ page }) => {
  await page.setContent('<p>1')
  expect(await page.textContent('p')).toBe('2')
})

// `recheck` keeps the list of failures in a place of its own.
test('once', async ({ page }) => {
  await page.setContent('<p>1')
  expect(process.env.PLAYWRIGHT_LAST_RUN_OUTPUT_FILE).toBeTruthy()
})

test('never', async ({ page }) => {
  await page.setContent('<p>1')
})
