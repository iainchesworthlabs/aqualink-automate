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
