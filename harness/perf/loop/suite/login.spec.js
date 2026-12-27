import { expect, test } from './base.js'

test.use({ storageState: { cookies: [], origins: [] } })

test('a wrong password is refused', async ({ page }) => {
  await page.goto('/')
  await expect(page).toHaveURL(/\/login$/)
  await page.getByLabel('Email').fill('tester@example.com')
  await page.getByLabel('Password').fill('nonsense')
  await page.keyboard.press('Enter')
  await expect(page.getByRole('alert')).toHaveText('Wrong email or password')
})

test('signing in and out', async ({ page, context }) => {
  await page.goto('/login')
  await page.getByLabel('Email').fill('tester@example.com')
  await page.getByLabel('Password').fill('made-up-password')
  await page.getByRole('button', { name: 'Sign in' }).click()
  await expect(page.getByText('tester@example.com')).toBeVisible()
  expect((await context.cookies()).find((c) => c.name === 'session')).toMatchObject({ httpOnly: true, secure: true, sameSite: 'Lax' })
  await page.getByRole('button', { name: 'Sign out' }).click()
  await expect(page.getByRole('heading', { name: 'Sign in' })).toBeVisible()
  await page.goto('/orders')
  await expect(page).toHaveURL(/\/login$/)
})
