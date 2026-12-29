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

test('another browser does not show the panel setup', async ({ page }) => {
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
