import { expect, test } from './base.js'

test('key figures and charts', async ({ page }) => {
  await page.goto('/')
  await expect(page.getByRole('region', { name: 'Key figures' }).locator('.figure').first()).toHaveText('$48,123.00')
  await expect(page.getByRole('region', { name: 'Key figures' })).toMatchAriaSnapshot(`
    - region "Key figures":
      - article:
        - heading "Revenue" [level=2]
      - article:
        - heading "Orders" [level=2]
        - paragraph: 1,284
  `)
  await expect(page.locator('.recharts-area-area')).toBeVisible()
  await expect(page.locator('.recharts-bar-rectangle')).toHaveCount(8)
})

test('a longer range', async ({ page }) => {
  await page.goto('/')
  await page.getByRole('button', { name: '90 days' }).click()
  await expect(page.locator('.figure').first()).toHaveText('$144,369.00')
  await expect(page.getByRole('button', { name: '90 days' })).toHaveAttribute('aria-pressed', 'true')
})

test('point at the chart', async ({ page }) => {
  await page.goto('/')
  const chart = page.getByRole('region', { name: 'Revenue' }).locator('.recharts-surface').first()
  await expect(page.locator('.recharts-area-area')).toBeVisible()
  const box = await chart.boundingBox()
  await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2, { steps: 8 })
  await expect(page.locator('.recharts-tooltip-wrapper').first()).toContainText('revenue')
})

test('a failing server can be asked again', async ({ page }) => {
  let isBroken = true
  await page.route('**/api/overview*', (r) => (isBroken ? r.fulfill({ status: 500, json: { message: 'broken' } }) : r.continue()))
  await page.goto('/')
  await expect(page.getByRole('alert')).toContainText('Couldn’t load the overview.')
  isBroken = false
  await page.getByRole('button', { name: 'Try again' }).click()
  await expect(page.locator('.figure')).toHaveCount(4)
})
