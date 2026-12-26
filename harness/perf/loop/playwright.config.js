// What a team would have: a sign-in that all tests share, traces, pictures and videos of failures.
import { defineConfig, devices } from '@playwright/test'

const { BROWSER, BASE_URL, OUT = './out', PICTURES = `${OUT}/pictures`, VIDEO = 'retain-on-failure', TRACE = 'retain-on-failure', WORKERS = '1', RETRIES = '0' } = process.env

export default defineConfig({
  testDir: './suite',
  outputDir: `${OUT}/results`,
  snapshotPathTemplate: `${PICTURES}/{arg}{ext}`,
  fullyParallel: true,
  workers: Number(WORKERS),
  retries: Number(RETRIES),
  timeout: 20_000,
  reporter: [['list'], ['json', { outputFile: `${OUT}/report.json` }], ['html', { open: 'never', outputFolder: `${OUT}/html` }]],
  use: {
    baseURL: BASE_URL, ignoreHTTPSErrors: true, trace: TRACE, video: VIDEO, screenshot: 'only-on-failure',
    launchOptions: { executablePath: BROWSER },
  },
  projects: [
    { name: 'sign in', testMatch: /sign-in\.setup\.js/, use: { ...devices['Desktop Chrome'] } },
    { name: 'app', testMatch: /\.spec\.js/, dependencies: ['sign in'], use: { ...devices['Desktop Chrome'], storageState: `${OUT}/session.json` } },
  ],
})
