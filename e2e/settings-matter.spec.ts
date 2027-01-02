import { test, expect } from '@playwright/test';

test('Settings warns when Home Assistant gets the devices from MQTT and from Matter', async ({ page }) => {
  const errors: string[] = [];
  page.on('pageerror', (error) => errors.push(error.message));
  let discovery = true;
  await page.route('**/api/diagnostics/matter', (route) => route.fulfill({ json: { enabled: true } }));
  await page.route('**/api/diagnostics/mqtt', (route) => route.fulfill({ json: { enabled: true, home_assistant_enabled: discovery } }));
  await page.goto('/#settings');
  await expect(page.locator('#matter-mqtt-warning')).toBeVisible();

  discovery = false;
  const answer = page.waitForResponse('**/api/diagnostics/mqtt');
  await page.reload();
  await answer;
  await expect(page.locator('#matter-mqtt-warning')).toBeHidden();
  expect(errors).toEqual([]);
});
