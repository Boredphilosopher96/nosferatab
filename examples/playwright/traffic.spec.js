import { expect, test } from './test.js';

test.beforeEach(async ({ page }) => {
  await page.goto('/');
  await expect(page.getByRole('heading', { name: 'Traffic' })).toBeVisible();
});

test('the filter narrows the table', async ({ page }) => {
  await page.getByLabel('Filter pages').fill('docs');
  await expect(page.getByText('2,019 pages')).toBeVisible();
  await expect(page.getByRole('cell', { name: '/docs/page-7', exact: true })).toBeVisible();
});

test('a click on a heading sorts', async ({ page }) => {
  await page.getByRole('button', { name: 'Visits' }).click();
  await expect(page.getByRole('row').nth(1)).toContainText('49,990');
  await page.getByRole('button', { name: 'Visits' }).click();
  await expect(page.getByRole('row').nth(1)).toHaveText(/\D1\d{1,2}%$/);
});

test('the table draws only the rows in sight', async ({ page }) => {
  const table = page.getByRole('table', { name: 'Pages' });
  await table.hover();
  await page.mouse.wheel(0, 32_000);
  await expect(page.getByRole('cell', { name: /page-1003$/ })).toBeVisible();
  expect(await table.getByRole('row').count()).toBeLessThan(30);
});

test('the chart names the day under the mouse', async ({ page }) => {
  await page.locator('canvas').hover({ force: true });
  await expect(page.getByRole('tooltip')).toHaveText('Sep 30: 4,073 visits');
  expect((await page.locator('.chart').screenshot()).length).toBeGreaterThan(1000);
});

test('Export saves the rows', async ({ page }) => {
  await page.getByRole('button', { name: 'Export' }).click();
  await expect(page.getByRole('status')).toHaveText('Exported 10,000 rows');
});
