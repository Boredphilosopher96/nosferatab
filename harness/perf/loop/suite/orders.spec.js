import fs from 'node:fs'
import { expect, test } from './base.js'

test.beforeEach(async ({ page }) => {
  await page.goto('/orders')
  await expect(page.getByText('240 orders')).toBeVisible()
})
const rows = (page) => page.locator('tbody tr')

test('search narrows the table', async ({ page }) => {
  await page.getByLabel('Search orders').pressSequentially('Ada')
  await expect(page.getByText('240 orders')).toBeHidden()
  for (const cell of await rows(page).locator('td:nth-child(2)').allTextContents()) expect(cell).toContain('Ada')
  await page.getByLabel('Search orders').fill('nobody at all')
  await expect(rows(page)).toHaveCount(0)
})

test('filter by status', async ({ page }) => {
  await page.getByLabel('Status').selectOption('late')
  await expect(rows(page).first().locator('.tag')).toHaveText('late')
  expect(new Set(await page.locator('tbody .tag').allTextContents())).toEqual(new Set(['late']))
})

test('sort by total', async ({ page }) => {
  await page.getByRole('button', { name: 'Total' }).click()
  await expect(page.getByRole('columnheader', { name: 'Total' })).toHaveAttribute('aria-sort', 'descending')
  const totals = (await page.locator('tbody td:last-child').allTextContents()).map((t) => Number(t.replace(/[$,]/g, '')))
  expect(totals).toEqual([...totals].sort((a, b) => b - a))
})

test('turn pages to the end', async ({ page }) => {
  for (let i = 2; i <= 10; i++) {
    await page.getByRole('button', { name: 'Next' }).click()
    await expect(page.getByText(`Page ${i} of 10`)).toBeVisible()
  }
  await expect(page.getByRole('button', { name: 'Next' })).toBeDisabled()
  await expect(rows(page)).toHaveCount(15)
})

test('mark an order as paid', async ({ page }) => {
  const row = rows(page).filter({ hasText: 'late' }).first()
  const id = await row.locator('td').first().textContent()
  await row.click()
  const dialog = page.getByRole('dialog', { name: `Order ${id}` })
  await dialog.getByRole('button', { name: 'Mark as paid' }).click()
  await expect(dialog).toBeHidden()
  await expect(rows(page).filter({ hasText: id }).locator('.tag')).toHaveText('paid')
})

test('close the dialog with Escape', async ({ page }) => {
  await rows(page).nth(3).click()
  await expect(page.getByRole('dialog')).toBeVisible()
  await page.keyboard.press('Escape')
  await expect(page.getByRole('dialog')).toHaveCount(0)
})

test('export what was found', async ({ page }) => {
  await page.getByLabel('Status').selectOption('open')
  const [download] = await Promise.all([page.waitForEvent('download'), page.getByRole('button', { name: 'Export' }).click()])
  expect(download.suggestedFilename()).toBe('orders.csv')
  expect(fs.readFileSync(await download.path(), 'utf8').split('\n')[0]).toBe('id,customer,total')
})
