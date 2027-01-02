import { test, expect } from '@playwright/test';

/**
 * Alert bell state on connect.
 *
 * AlertTransition frames carry edges only, so the bell must take its starting state from
 * the `alerts` list in the SystemStateUpdate frame that the server sends on connect. The
 * socket is mocked so that the alert state is deterministic.
 */

const connectFrame = (alerts: object[]) => JSON.stringify({
  type: 'SystemStateUpdate',
  payload: { state: 'ready', pool_configuration: 'SingleBody', equipment_mode: 'Normal', alerts },
});

const commsLoss = {
  condition: 'serial_comms_loss', state: 'raised', ts: 1700000000,
  detail: 'No protocol message decoded for 60 s', params: { timeout_seconds: 60 },
};

test('an alert raised before the page opened is shown, and is dropped after a reconnect without it', async ({ page }) => {
  let connections = 0;
  await page.routeWebSocket('**/ws/equipment', (ws) => {
    connections += 1;
    ws.send(connectFrame(connections === 1 ? [commsLoss] : []));
    if (connections === 1) setTimeout(() => ws.close(), 3000);
  });

  await page.goto('/');
  await expect(page.locator('.alerts-badge')).toHaveText('1');
  await page.locator('.alerts-bell').click();
  await expect(page.locator('.alerts-dd-title')).toHaveText('Serial comms lost');

  await expect(page.locator('.alerts-badge')).toBeHidden({ timeout: 15_000 });
});

test('a silent device is named by its translated kind and its bus address', async ({ page }) => {
  await page.routeWebSocket('**/ws/equipment', (ws) => {
    ws.send(connectFrame([{
      condition: 'device_lost_comms', state: 'raised', ts: 1700000000,
      detail: 'No reply from: Chlorinator (0x50), Light (0xf0)',
      params: { devices: [{ kind: 'chlorinator', id: '0x50' }, { kind: 'light', id: '0xf0' }] },
    }]));
  });

  await page.goto('/');
  await page.locator('.alerts-bell').click();
  await expect(page.locator('.alerts-dd-title')).toHaveText('Device not responding');
  await expect(page.locator('.alerts-dropdown')).toContainText('No reply from: Chlorinator (0x50), Light (0xf0)');

  await page.evaluate(async () => { await (window as any).Alpine.store('i18n').setLocale('de'); });
  await expect(page.locator('.alerts-dropdown')).toContainText('Keine Antwort von: Chlorinator (0x50), Licht (0xf0)');
  // The locale choice syncs to the server preferences, so restore it for the other tests.
  await page.evaluate(async () => { await (window as any).Alpine.store('i18n').setLocale('en'); });
});

test('a heater fault is shown in the alerts menu and in the heater card of the dashboard', async ({ page }) => {
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({
    json: { buttons: [{ id: 'heat-pump', label: 'Heat Pump', device_type: 'Heater', status: 'Enabled', controllable: true }] },
  }));
  await page.routeWebSocket('**/ws/equipment', (ws) => {
    ws.send(connectFrame([{
      condition: 'heater_fault', state: 'raised', ts: 1700000000,
      detail: 'Heat pump (0x70): Low refrigerant pressure',
      params: { heaters: [{ kind: 'heat_pump', id: '0x70', faults: ['LowRefrigerantPressure'] }] },
    }]));
    setTimeout(() => ws.send(JSON.stringify({ type: 'AlertTransition', payload: { condition: 'heater_fault', state: 'cleared', ts: 1700000100, detail: '' } })), 4000);
  });

  await page.goto('/');
  await expect(page.locator('.heater-fault')).toHaveText('Heater fault: Heat pump (0x70): Low refrigerant pressure');
  await page.locator('.alerts-bell').click();
  await expect(page.locator('.alerts-dd-title')).toHaveText('Heater fault');
  await expect(page.locator('.alerts-dd-detail')).toHaveText('Heat pump (0x70): Low refrigerant pressure');

  await expect(page.locator('.heater-fault')).toBeHidden({ timeout: 10_000 });
});
