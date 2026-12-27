import { test, expect } from '@playwright/test';

test('the dashboard explains what the panel does by itself', async ({ page }) => {
  let notify: (type: string, payload: object) => void = () => {};
  await page.routeWebSocket(/\/ws\/equipment$/, (socket) => {
    notify = (type, payload) => socket.send(JSON.stringify({ type, payload }));
    notify('SystemStateUpdate', { state: 'ready', pool_configuration: 'Unknown', equipment_mode: 'Normal', alerts: [] });
  });
  await page.route('**/api/equipment', (route) => route.fulfill({ json: {
    configuration: { pool_configuration: 'Known', panel_activity: 'TemperatureCheck', bodies: [] },
  } }));
  await page.goto('/');

  const text = page.locator('.sec-equip [role="status"]').first();
  await expect(text).toContainText('Temperature check');

  notify('CirculationUpdate', { heater_cooldown: true, panel_activity: 'HeaterCooldown', bodies: [] });
  await expect(text).toContainText('Heater cooldown');

  notify('CirculationUpdate', { heater_cooldown: true, panel_activity: 'SolarHeatHold', bodies: [] });
  await expect(text).toContainText('Solar heat was on');

  // A newer server can send a value that this page does not know.
  notify('CirculationUpdate', { panel_activity: 'SomethingNew', bodies: [] });
  await expect(text).toBeHidden();
});
