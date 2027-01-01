import { test, expect } from '@playwright/test';

/**
 * E2E — the parts of the web UI for a wall panel, and Administration with the login off.
 *
 * The Linux panel (panel/system/kiosk.py) gives the page a WebKit message handler. The test plays that handler.
 */

test('a wall panel can open its own setup from Settings', async ({ page }) => {
  await page.addInitScript(() => {
    const sent: unknown[] = [];
    Object.assign(window, { sent, webkit: { messageHandlers: { panel: { postMessage: (message: unknown) => sent.push(message) } } } });
  });
  await page.goto('/#settings');
  await page.locator('#settings-wall-panel').getByRole('button', { name: 'Open panel setup' }).click();
  expect(await page.evaluate(() => (window as unknown as { sent: unknown[] }).sent)).toContainEqual({ setup: true });
});

test('a wall panel can open its own setup from Quick Controls', async ({ page }) => {
  await page.addInitScript(() => {
    const sent: unknown[] = [];
    Object.assign(window, { sent, webkit: { messageHandlers: { panel: { postMessage: (message: unknown) => sent.push(message) } } } });
  });
  await page.goto('/#simple');
  await page.locator('.simple-view').getByRole('button', { name: 'Panel setup' }).click();
  expect(await page.evaluate(() => (window as unknown as { sent: unknown[] }).sent)).toContainEqual({ setup: true });
});

test('another browser does not show the panel setup', async ({ page }) => {
  await page.goto('/#simple');
  await expect(page.locator('.simple-link', { hasText: 'All controls' })).toBeVisible();
  await expect(page.locator('.simple-panel')).toBeHidden();
  await page.goto('/#settings');
  await expect(page.locator('#settings-open-setup')).toBeVisible();
  await expect(page.locator('#settings-wall-panel')).toBeHidden();
});

test('without the login, Administration says so and asks for nothing that the server does not have', async ({ page }) => {
  const missing: string[] = [];
  page.on('response', (response) => { if (response.status() === 404) missing.push(new URL(response.url()).pathname); });
  await page.goto('/#settings');
  await page.locator('nav').getByRole('button', { name: 'Administration' }).click();
  await expect(page.locator('.admin-card')).toContainText('The login is off');
  await expect(page.locator('.admin-tab')).toHaveText(['Backup']);
  await expect(page.locator('.admin-card').getByRole('alert')).toHaveCount(0);
  expect(missing.filter((path) => /entitlements|users|groups|apikeys|kiosk|pairing/.test(path))).toEqual([]);
});

test('a wall panel keeps its own language, and gives a change to the panel only', async ({ page }) => {
  await page.addInitScript(() => {
    const sent: unknown[] = [];
    Object.assign(window, { sent, panelLanguage: 'de', webkit: { messageHandlers: { panel: { postMessage: (message: unknown) => sent.push(message) } } } });
    localStorage.setItem('locale', 'de');
  });
  const saved: string[] = [];
  await page.route('**/api/preferences', async (route) => {
    if (route.request().method() === 'PUT') { saved.push(route.request().postData() ?? ''); await route.fulfill({ json: {} }); return; }
    const answer = await route.fetch();
    const preferences = await answer.json();
    await route.fulfill({ response: answer, json: { ...preferences, ui: { ...preferences.ui, locale: 'fr' } } });
  });
  const read = page.waitForResponse('**/api/preferences');
  await page.goto('/#settings');
  await read;
  await expect(page.locator('html')).toHaveAttribute('lang', 'de');
  await expect(page.getByText('Gilt nur für dieses Wandpanel.')).toBeVisible();
  await page.getByLabel('Sprache', { exact: true }).selectOption('ja');
  await expect(page.locator('html')).toHaveAttribute('lang', 'ja');
  expect(await page.evaluate(() => (window as unknown as { sent: unknown[] }).sent)).toContainEqual({ language: 'ja' });
  expect(saved.filter((body) => body.includes('locale'))).toEqual([]);
});
