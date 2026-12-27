import { expect, test } from './base.js'

const PICTURE = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==', 'base64')

test('change the name', async ({ page }) => {
  await page.goto('/settings')
  await page.getByLabel('Name').fill('Someone Else')
  const [answer] = await Promise.all([page.waitForResponse((r) => r.url().endsWith('/api/me') && r.request().method() === 'POST'), page.getByRole('button', { name: 'Save' }).click()])
  expect(answer.status()).toBe(200)
  await expect(page.locator('.who strong')).toHaveText('Someone Else')
})

test('choose a picture', async ({ page }) => {
  await page.goto('/settings')
  await page.getByLabel('Picture').setInputFiles({ name: 'me.png', mimeType: 'image/png', buffer: PICTURE })
  await expect.poll(() => page.getByAltText('Your picture').evaluate((i) => i.naturalWidth)).toBe(1)
})

test('dark mode stays after a reload', async ({ page }) => {
  await page.goto('/settings')
  await page.getByRole('tab', { name: 'Appearance' }).click()
  await page.getByRole('switch').click()
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark')
  await page.reload()
  await expect(page.locator('body')).toHaveCSS('color', 'rgb(236, 238, 242)')
})

test('find a customer', async ({ page }) => {
  await page.goto('/customers')
  await expect(page.getByRole('listitem')).toHaveCount(80)
  await page.getByLabel('Find a customer').fill('holt')
  await expect(page.getByRole('listitem')).toHaveCount(10)
})
