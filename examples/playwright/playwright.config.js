import { defineConfig, devices } from '@playwright/test';

export default defineConfig({
  timeout: 15_000,
  use: {
    ...devices['Desktop Chrome'],
    baseURL: process.env.APP_URL ?? 'http://localhost:5173',
    // The first way: Playwright starts Nosferatab where it would start Chromium.
    launchOptions: { executablePath: process.env.BROWSER },
  },
});
