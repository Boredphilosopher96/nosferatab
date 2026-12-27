import { expect, test } from './base.js'

const look = (name, address, ready, more) => test(`looks as before: ${name}`, async ({ page }) => {
  await page.goto(address)
  await expect(page.locator(ready).first()).toBeVisible()
  await more?.(page)
  await expect(page).toHaveScreenshot(`${name}.png`, { fullPage: true })
})
look('overview', '/', '.recharts-bar-rectangle')
look('orders', '/orders', 'tbody tr')
look('order', '/orders', 'tbody tr', (page) => page.locator('tbody tr').nth(2).click())
look('new-order', '/orders/new', 'form')
look('customers', '/customers', '.people li')
look('settings-dark', '/settings', '.tabs', async (page) => { await page.getByRole('tab', { name: 'Appearance' }).click(); await page.getByRole('switch').click() })
