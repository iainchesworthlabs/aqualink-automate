import { test, expect, type Page } from '@playwright/test';

/**
 * E2E — a page that is open while the app gets an update.
 *
 * Under Home Assistant ingress there is no service worker that reloads the page, so the page
 * compares the version of the server after each reconnection. The socket and the version are
 * mocked, because the test server does not change its version.
 */

test.use({ serviceWorkers: 'block' });

async function openPage(page: Page, versionAfter: string) {
  const state = { version: '1.0.0', loads: 0, restart: () => {} };
  page.on('load', () => { state.loads += 1; });
  await page.route('**/api/version', (route) => route.fulfill({ json: { software_version: { version: state.version } } }));
  await page.routeWebSocket('**/ws/equipment', (ws) => {
    state.restart = () => { state.version = versionAfter; ws.close(); };
  });
  const isKnown = page.waitForResponse('**/api/version');
  await page.goto('/');
  await isKnown;
  await expect.poll(() => page.evaluate(() => (window as any).Alpine.store('pool').softwareVersion)).toBe('1.0.0');
  return state;
}

const shownVersion = (page: Page) => page.evaluate(() => (window as any).Alpine.store('pool').softwareVersion);

test('an open page loads again after an update of the app, one time', async ({ page }) => {
  const state = await openPage(page, '1.0.1');
  state.restart();
  await expect.poll(() => state.loads, { timeout: 15_000 }).toBe(2);
  await page.waitForTimeout(3000);
  expect(state.loads).toBe(2);
});

test('a restart without an update does not load the page again', async ({ page }) => {
  const state = await openPage(page, '1.0.0');
  const again = page.waitForResponse('**/api/version');
  state.restart();
  await again;
  await page.waitForTimeout(3000);
  expect(state.loads).toBe(1);
});

test('the page does not load again while a person uses it', async ({ page }) => {
  const state = await openPage(page, '1.0.1');
  await page.keyboard.press('Tab');
  state.restart();
  await expect.poll(() => shownVersion(page), { timeout: 15_000 }).toBe('1.0.1');
  await page.waitForTimeout(3000);
  expect(state.loads).toBe(1);
});

test('the language files have the version that is in the address of the scripts', async ({ page }) => {
  // The build adds the version to the addresses in index.html. The test server supplies the source files.
  await page.route('/', async (route) => {
    const response = await route.fetch();
    await route.fulfill({ response, body: (await response.text()).replaceAll(/\.js(\?v=\w+)?"/g, '.js?v=abc123"') });
  });
  // The server preferences replace the local choice, and an earlier test can have set them.
  await page.route('**/api/preferences', async (route) => {
    const response = await route.fetch();
    const preferences = await response.json();
    await route.fulfill({ response, json: { ...preferences, ui: { ...preferences.ui, locale: 'de' } } });
  });
  await page.addInitScript(() => localStorage.setItem('locale', 'de'));
  const catalog = page.waitForResponse(/\/i18n\/de\.js/);
  await page.goto('/');

  expect((await catalog).url()).toMatch(/\/i18n\/de\.js\?v=abc123$/);
  expect((await catalog).status()).toBe(200);
  await expect(page.locator('html')).toHaveAttribute('lang', 'de');
});
