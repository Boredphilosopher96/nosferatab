// Tests that fail on purpose, for `nosferatab recheck`. ../check.mjs runs them.
import { defineConfig } from '@playwright/test'

export default defineConfig({
  outputDir: '../out/recheck',
  reporter: 'list',
  use: { launchOptions: { executablePath: process.env.BROWSER } },
})
