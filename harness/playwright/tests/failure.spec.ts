import { test, expect } from '@playwright/test'

// Fails once, so that the runner takes a screenshot, a video and a trace. check.mjs looks at them.
test('passes on the second try', async ({ page }, info) => {
  await page.goto('/')
  await expect(page.getByRole('listitem')).toHaveCount(4)
  await page.getByTestId('good-1').getByRole('button').click()
  expect(info.retry, 'the first try fails on purpose').toBe(1)
})
