import { test, expect } from '@playwright/test'

test('shows and searches the goods', async ({ page }) => {
  await page.goto('/')
  await expect(page).toHaveTitle('Mug shop')
  const goods = page.getByRole('list', { name: 'Goods' }).getByRole('listitem')
  await expect(goods).toHaveCount(4)
  await page.getByPlaceholder('Name of a thing').fill('mug')
  await expect(goods).toHaveCount(2)
  await expect(goods.getByRole('heading')).toHaveText(['Red mug', 'Blue mug'])
})

test('fills the cart and keeps it', async ({ page, isMobile }) => {
  await page.goto('/')
  const add = page.getByTestId('good-3').getByRole('button', { name: 'Add' })
  if (isMobile) await add.tap()
  else await add.click()
  await expect(page.getByRole('status')).toHaveText('1 in your cart, €1,239.99')
  await page.getByRole('listitem').filter({ hasText: 'Spoon' }).getByRole('button').click()
  await expect(page.getByRole('status')).toContainText('2 in your cart')
  await page.reload()
  await expect(page.getByRole('status')).toContainText('2 in your cart')
})

test('fits the screen', async ({ page, isMobile }) => {
  await page.goto('/')
  await expect(page.getByRole('navigation', { name: 'Main' })).toBeVisible({ visible: !isMobile })
  const box = await page.getByTestId('good-1').boundingBox()
  expect(box!.x).toBe(24)
  expect(await page.evaluate(() => [innerWidth, devicePixelRatio])).toEqual(isMobile ? [412, 2.625] : [1280, 1])
})

test('mocked answers', async ({ page }) => {
  await page.route('**/api/goods*', (route) => route.fulfill({ json: [{ id: 9, name: 'Mocked', price: 1 }] }))
  const asked = page.waitForResponse((r) => r.url().includes('/api/goods') && r.status() === 200)
  await page.goto('/')
  expect(await (await asked).json()).toHaveLength(1)
  await expect(page.getByTestId('good-9')).toContainText('Mocked')
  await page.unroute('**/api/goods*')
  await page.route('**/api/goods*', (route) => route.abort())
  const failed = page.waitForEvent('requestfailed')
  await page.reload()
  expect((await failed).url()).toContain('/api/goods')
})
