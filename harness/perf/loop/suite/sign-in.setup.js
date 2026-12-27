import { expect, test } from '@playwright/test'

test('sign in', async ({ page }) => {
  await page.goto('/login')
  await page.getByLabel('Email').fill('tester@example.com')
  await page.getByLabel('Password').fill('made-up-password')
  await page.getByRole('button', { name: 'Sign in' }).click()
  await expect(page.getByRole('heading', { name: 'Overview' })).toBeVisible()
  await page.context().storageState({ path: `${process.env.OUT ?? './out'}/session.json` })
})
