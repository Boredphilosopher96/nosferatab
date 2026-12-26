import { test, expect } from '@playwright/test'

test('pictures stay the same', async ({ page }, info) => {
  await page.goto('/')
  await expect(page.getByRole('listitem')).toHaveCount(4)
  const full = await page.screenshot({ fullPage: true })
  expect(full.readUInt32BE(16)).toBe(1280)
  // The first call writes the picture and the second compares with it, both after the page has come to rest.
  await page.getByTestId('good-1').screenshot({ path: info.snapshotPath('good.png'), animations: 'disabled' })
  await expect(page.getByTestId('good-1')).toHaveScreenshot('good.png')
  await page.getByRole('heading', { name: 'Red mug' }).evaluate((e) => { e.style.color = 'red' })
  await expect(page.getByTestId('good-1')).not.toHaveScreenshot('good.png')
})
