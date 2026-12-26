import { expect, test } from './base.js'

test('a form says what is missing', async ({ page }) => {
  await page.goto('/orders/new')
  await page.getByLabel('Quantity').fill('none')
  await page.getByRole('button', { name: 'Save order' }).click()
  await expect(page.locator('.problem')).toHaveText(['Enter a customer', 'Enter a whole number above 0', 'Enter a price'])
  await expect(page.getByLabel('Customer')).toHaveAttribute('aria-invalid', 'true')
})

test('add an order', async ({ page }) => {
  await page.goto('/orders')
  await page.getByRole('link', { name: 'New order' }).click()
  await page.getByLabel('Customer').fill('Wren Test')
  await page.getByLabel('Quantity').fill('3')
  await page.getByLabel('Price').fill('19.50')
  await page.getByLabel('Note').fill('Leave it at the door.\nThank you.')
  await page.getByLabel('Rush order').check()
  await expect(page.getByText('Total $64.35')).toBeVisible()
  await page.getByRole('button', { name: 'Save order' }).click()
  await expect(page.getByText('241 orders')).toBeVisible()
  await expect(page.locator('tbody tr').first()).toContainText('Wren Test')
})

test('fill the form with the keyboard', async ({ page }) => {
  await page.goto('/orders/new')
  await page.getByLabel('Customer').focus()
  for (const text of ['Keyboard Person', '2', '5']) {
    await page.keyboard.press('ControlOrMeta+A')
    await page.keyboard.type(text)
    await page.keyboard.press('Tab')
  }
  await expect(page.getByLabel('Note')).toBeFocused()
  await expect(page.getByText('Total $10.00')).toBeVisible()
})
