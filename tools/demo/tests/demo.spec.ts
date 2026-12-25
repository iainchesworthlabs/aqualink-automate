import { expect, test, type Page } from '@playwright/test';

const VIEWS = ['dashboard', 'detailed', 'trends', 'schedules', 'settings', 'about', 'diagnostics'];

// What the application in the page answers.
async function get(page: Page, path: string) {
  return page.evaluate(async (url) => (await fetch(url)).json(), path);
}

async function deviceState(page: Page, label: string): Promise<string | undefined> {
  // A list is null until the application finds its first device.
  const { auxillaries, heaters, pumps } = await get(page, '/api/equipment/devices');
  return [auxillaries, heaters, pumps].flatMap((devices) => devices ?? []).find((device) => device.label === label)?.state;
}

test.beforeEach(async ({ page }) => {
  await page.goto('./');
  await expect(page.locator('.demo-notice')).toContainText('Demo with a simulated pool');
  await expect.poll(async () => (await get(page, '/api/health/detailed')).ready, { timeout: 20_000 }).toBe(true);
  await expect(page.locator('.startup-banner')).toBeHidden();
});

test('a control changes the simulated equipment', async ({ page }) => {
  await expect.poll(() => deviceState(page, 'Pool Light')).toBe('Off');
  await page.getByRole('button', { name: 'Pool Light' }).first().click();
  await expect.poll(() => deviceState(page, 'Pool Light')).toBe('On');
});

test('the application reads the menus of the simulated controller', async ({ page }) => {
  await expect.poll(async () => (await get(page, '/api/controller/schedules')).schedules.length, { timeout: 30_000 }).toBeGreaterThan(0);

  const { chemistry, configuration } = await get(page, '/api/equipment');
  expect(configuration.validation.passed).toBe(true);
  expect(chemistry.chlorinator.pool_setpoint_percent).toBe(45);
});

test('the pool has a past', async ({ page }) => {
  const now = Math.floor(Date.now() / 1000);
  const series = await get(page, '/api/history/series');
  expect(series.find((entry: { key: string }) => entry.key === 'temp/pool').first_ts).toBeLessThan(now - 28 * 86400);

  const { currency, days } = await get(page, '/api/energy');
  expect(currency).toBe('AUD');
  expect(days.length).toBeGreaterThan(28);
});

test('every view opens without errors, and nothing contacts a server', async ({ page, baseURL }) => {
  const problems: string[] = [];
  page.on('pageerror', (error) => problems.push(String(error)));
  page.on('console', (message) => {
    if (['error', 'warning'].includes(message.type())) { problems.push(message.text()); }
  });
  page.on('request', (request) => {
    const url = request.url();
    const isPageData = url.startsWith('data:') || url.startsWith('blob:');
    if (!isPageData && (!url.startsWith(baseURL!) || url.includes('/api/'))) { problems.push(`request to ${url}`); }
  });
  page.on('response', (response) => {
    if (response.status() >= 400) { problems.push(`${response.status()} for ${response.url()}`); }
  });

  await page.reload();
  for (const view of VIEWS) {
    await page.evaluate((hash) => { window.location.hash = hash; }, view);
    await page.waitForTimeout(500);
    expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth), `${view} fits the screen`).toBe(true);
  }
  expect(problems).toEqual([]);
});
