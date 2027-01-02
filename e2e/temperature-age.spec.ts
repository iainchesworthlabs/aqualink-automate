import { test, expect } from '@playwright/test';

test('the age of an old temperature does not draw the page again each second', async ({ page }) => {
  await page.route(/\/api\/equipment$/, async (route) => {
    const response = await route.fetch();
    const body = await response.json();
    const old = Math.floor(Date.now() / 1000) - 25 * 60 - 10;
    body.temperatures = { ...body.temperatures, staleness_threshold_seconds: 600, air: { celsius: 18, fahrenheit: 64.4, last_updated: old, stale: true } };
    await route.fulfill({ response, json: body });
  });
  await page.routeWebSocket(/\/ws\//, () => {});  // No new value arrives.
  await page.goto('/#dashboard');
  const caption = page.locator('.summary-strip').getByText('Last reading 25m ago');
  await expect(caption).toBeVisible();

  const changes = await caption.evaluate((element) => new Promise<number>((resolve) => {
    let count = 0;
    new MutationObserver((list) => { count += list.length; }).observe(element, { childList: true, characterData: true, subtree: true });
    setTimeout(() => resolve(count), 3500);
  }));
  expect(changes).toBe(0);
});
