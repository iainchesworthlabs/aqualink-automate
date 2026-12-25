import { test, expect, type Page, type WebSocketRoute } from '@playwright/test';

/**
 * A dashboard that stays open, for example on a wall, must show that its values are
 * old when the server is gone, and must recover without a person.
 */

// A service worker would send the requests past the mocks.
test.use({ serviceWorkers: 'block' });

const commandsEnabled = (page: Page) =>
  page.evaluate(() => (window as any).Alpine?.store('system')?.commandsEnabled);

test('a lost connection shows the banner, locks the controls, and recovers', async ({ page }) => {
  test.setTimeout(60_000);
  let available = true;
  let socket: WebSocketRoute | undefined;
  await page.routeWebSocket(/\/ws\/equipment$/, (ws) => {
    if (!available) {
      ws.close();
      return;
    }
    socket = ws;
    ws.connectToServer();
  });
  await page.goto('/');
  const banner = page.locator('#offline-banner');
  await expect.poll(() => commandsEnabled(page)).toBe(true);
  await expect(banner).toBeHidden();

  available = false;
  await page.route('**/api/**', (route) => route.abort());
  await socket!.close();
  await expect.poll(() => commandsEnabled(page)).toBe(false);
  await expect(banner).toBeVisible();
  await expect(banner).toContainText('No connection to the server');
  await expect(banner).not.toContainText('--');

  available = true;
  await page.unroute('**/api/**');
  const reload = page.waitForResponse(/\/api\/equipment$/);
  await expect(banner).toBeHidden({ timeout: 35_000 });
  await reload;
  await expect.poll(() => commandsEnabled(page)).toBe(true);
});

test('a server that disappears without closing the connection is found', async ({ page }) => {
  test.setTimeout(60_000);
  await page.goto('/');
  await expect.poll(() => commandsEnabled(page)).toBe(true);

  // Offline mode does not close a WebSocket that is open, the same as a network that breaks.
  await page.context().setOffline(true);
  expect(await commandsEnabled(page)).toBe(true);
  await expect(page.locator('#offline-banner')).toBeVisible({ timeout: 28_000 });
  expect(await commandsEnabled(page)).toBe(false);

  await page.context().setOffline(false);
  await expect(page.locator('#offline-banner')).toBeHidden({ timeout: 20_000 });
  expect(await commandsEnabled(page)).toBe(true);
});

test('a correction of the device clock loads the data again', async ({ page }) => {
  await page.goto('/');
  await expect.poll(() => commandsEnabled(page)).toBe(true);
  const reload = page.waitForResponse(/\/api\/equipment$/);
  await page.evaluate(() => {
    const now = Date.now.bind(Date);
    Date.now = () => now() + 3_600_000;
  });
  await reload;
});
