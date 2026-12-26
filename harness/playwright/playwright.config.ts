// What `npm init playwright` writes, with the browser's path. A test suite that people have is started this
// way, so nothing here may be set only to make Nosferatab pass.
import { defineConfig, devices } from '@playwright/test'

const port = Number(process.env.PORT ?? 4173)

export default defineConfig({
  testDir: './tests',
  outputDir: './out/results',
  snapshotPathTemplate: './out/pictures/{projectName}-{arg}{ext}',
  fullyParallel: true,
  retries: 1,
  workers: 3,
  reporter: [['list'], ['json', { outputFile: './out/report.json' }], ['html', { open: 'never', outputFolder: './out/html' }]],
  use: {
    baseURL: `http://127.0.0.1:${port}`,
    trace: 'on-first-retry',
    screenshot: 'only-on-failure',
    video: 'retain-on-failure',
    launchOptions: { executablePath: process.env.BROWSER },
  },
  projects: [
    { name: 'desktop', use: { ...devices['Desktop Chrome'] } },
    { name: 'phone', use: { ...devices['Pixel 7'] }, testMatch: /shop\.spec/ },
  ],
  webServer: { command: `node app/server.mjs ${port}`, url: `http://127.0.0.1:${port}/`, reuseExistingServer: false },
})
