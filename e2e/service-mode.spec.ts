import { test, expect, type WebSocketRoute } from '@playwright/test';

/**
 * Service mode and Timeout mode on a page that is already open.
 *
 * The server sends a SystemStateUpdate frame when the mode of the controller changes. The
 * socket is mocked, because no recording goes into these modes.
 */

const stateFrame = (state: string, mode: string) => JSON.stringify({
  type: 'SystemStateUpdate',
  payload: { state, pool_configuration: 'SingleBody', equipment_mode: mode, alerts: [] },
});

test('an open page follows Service mode and Timeout mode', async ({ page }) => {
  let socket: WebSocketRoute;
  await page.routeWebSocket('**/ws/equipment', (ws) => {
    socket = ws;
    ws.send(stateFrame('ready', 'Normal'));
  });

  await page.goto('/');
  const pill = page.locator('.status-pill:visible');
  const banner = page.locator('.service-banner:not(#setup-banner):not(#offline-banner):not(#locked-banner)');
  const dialog = page.getByRole('dialog', { name: /Mode Active/ });
  const main = page.locator('main.app-container');

  await expect(pill.getByText('Ready')).toBeVisible();
  await expect(banner).toBeHidden();

  socket!.send(stateFrame('service_mode', 'Service'));
  await expect(dialog).toContainText('The pool controller is in Service Mode.');
  await dialog.getByRole('button', { name: 'Understood' }).click();
  await expect(dialog).toBeHidden();
  await expect(pill.getByText('Service Mode')).toBeVisible();
  await expect(banner).toContainText('Service Mode active');
  await expect(main).toHaveClass(/commands-disabled/);

  // The same state again does not open the closed message.
  socket!.send(stateFrame('service_mode', 'Service'));
  await page.waitForTimeout(300);
  await expect(dialog).toBeHidden();

  socket!.send(stateFrame('timeout_mode', 'TimeOut'));
  await expect(dialog).toContainText('The pool controller is in Timeout Mode.');
  await expect(pill.getByText('Timeout Mode')).toBeVisible();
  await expect(banner).toContainText('Timeout Mode active');

  // The message closes when the controller goes back to normal operation.
  socket!.send(stateFrame('ready', 'Normal'));
  await expect(dialog).toBeHidden();
  await expect(banner).toBeHidden();
  await expect(pill.getByText('Ready')).toBeVisible();
  await expect(main).not.toHaveClass(/commands-disabled/);
});
