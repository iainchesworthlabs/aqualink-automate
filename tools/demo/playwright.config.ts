import { defineConfig, devices } from '@playwright/test';
import { join } from 'node:path';

// Tests of the assembled browser demo (build/demo; make it with build_demo.py). It is served
// from a folder, as on the website, and there is no application server. Run:
//   npx playwright test --config tools/demo/playwright.config.ts

const PORT = Number(process.env.DEMO_TEST_PORT ?? 18090);

export default defineConfig({
  testDir: './tests',
  outputDir: '../../test-results/demo',
  forbidOnly: !!process.env.CI,
  retries: process.env.CI ? 1 : 0,
  reporter: 'list',
  use: { baseURL: `http://127.0.0.1:${PORT}/demo/` },
  projects: [
    { name: 'desktop', use: { ...devices['Desktop Chrome'] } },
    { name: 'phone', use: { ...devices['Pixel 7'] } },
  ],
  webServer: {
    command: `python3 -m http.server ${PORT} --bind 127.0.0.1 --directory "${join(__dirname, '..', '..', 'build')}"`,
    url: `http://127.0.0.1:${PORT}/demo/index.html`,
    reuseExistingServer: false,
    stderr: 'ignore',
  },
});
