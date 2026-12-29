import { test, expect, type Page } from '@playwright/test';

/**
 * The dashboard of a panel with separate equipment for the pool and the spa: each has its own
 * filter pump, and both can run at the same time. The equipment is mocked.
 */

// A service worker would send the requests past the mocks.
test.use({ serviceWorkers: 'block' });

const temperature = (celsius: number) =>
  ({ celsius, fahrenheit: celsius * 1.8 + 32, last_updated: Math.floor(Date.now() / 1000), stale: false });

async function openWith(page: Page, running: { pool: boolean; spa: boolean; spaStatus?: string }): Promise<string[]> {
  const toggled: string[] = [];
  const buttons = [
    ['Pool Pump', 'Pump', running.pool ? 'Running' : 'Off'], ['Spa Pump', 'Pump', running.spaStatus ?? (running.spa ? 'Running' : 'Off')],
    ['Pool Heat', 'Heater', 'Off'], ['Spa Heat', 'Heater', 'Heating'],
  ].map(([label, device_type, status], index) => ({ id: `b${index}`, label, device_type, status, controllable: true }));
  let notify: (type: string, payload: unknown) => void = () => {};

  await page.routeWebSocket(/\/ws\/equipment$/, (socket) => {
    notify = (type, payload) => socket.send(JSON.stringify({ type, payload }));
    notify('SystemStateUpdate', { state: 'ready', pool_configuration: 'DualBody_DualEquipment', equipment_mode: 'Normal', alerts: [] });
  });
  await page.route('**/api/preferences', (route) => route.fulfill({ json: { temperature_units: 'Celsius', ui: {} } }));
  await page.route('**/api/equipment', (route) => route.fulfill({ json: {
    temperatures: {
      pool: running.pool ? temperature(27) : null, spa: running.spa ? temperature(38) : null, air: temperature(24),
      pool_setpoint: temperature(28), spa_setpoint: temperature(39),
    },
    chemistry: { salt_ppm: 3600, ph: null, orp_mv: null, chlorinator: null },
    configuration: {
      pool_configuration: 'DualBody_DualEquipment', heater_cooldown: false, panel_activity: 'NoActivity',
      bodies: [{ id: 'Pool', label: 'Pool', is_active: running.pool }, { id: 'Spa', label: 'Spa', is_active: running.spa }],
    },
  } }));
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons } }));
  await page.route('**/api/equipment/buttons/*', async (route) => {
    const button = buttons.find((each) => each.id === route.request().url().split('/').pop())!;
    toggled.push(button.label);
    button.status = button.status === 'Off' ? 'Running' : 'Off';
    await route.fulfill({ json: { command_id: 'c1' } });
    notify('ButtonStateChange', { button_id: button.id, status: button.status, label: button.label });
    notify('CommandOutcome', { command_id: 'c1', state: 'Applied' });
  });
  await page.goto('/#dashboard');
  await expect(page.getByTestId('separate-circulation')).toBeVisible();
  return toggled;
}

const pressed = (page: Page, body: string) =>
  page.getByTestId(`circulation-${body}`).locator('[aria-pressed="true"]');

test('shows both pumps and both temperatures when both run', async ({ page }) => {
  await openWith(page, { pool: true, spa: true });
  await expect(pressed(page, 'pool')).toHaveText('On');
  await expect(pressed(page, 'spa')).toHaveText('On');
  await expect(page.getByText(/^27°/).filter({ visible: true }).first()).toBeVisible();
  await expect(page.getByText(/^38°/).filter({ visible: true }).first()).toBeVisible();
  // Only the second heater is on.
  await expect(page.getByText('Heater On').filter({ visible: true })).toBeVisible();
  await expect(page.getByText('Not circulating')).toHaveCount(0);
  await expect(page.getByText(/Shared pump/)).toHaveCount(0);
});

test('switches one pump and leaves the other one alone', async ({ page }) => {
  const toggled = await openWith(page, { pool: true, spa: false });
  await expect(pressed(page, 'spa')).toHaveText('Off');
  await page.getByTestId('circulation-spa').getByRole('button', { name: 'On' }).click();
  await expect(pressed(page, 'spa')).toHaveText('On');
  await expect(pressed(page, 'pool')).toHaveText('On');
  // The pump already runs, so nothing is sent.
  await page.getByTestId('circulation-pool').getByRole('button', { name: 'On' }).click();
  expect(toggled).toEqual(['Spa Pump']);
});

test('does not switch a pump when its state is not known', async ({ page }) => {
  const toggled = await openWith(page, { pool: true, spa: false, spaStatus: 'Unknown' });
  await expect(page.getByTestId('circulation-pool').getByRole('button', { name: 'Off' })).toBeEnabled();
  for (const name of ['Off', 'On']) {
    await expect(page.getByTestId('circulation-spa').getByRole('button', { name })).toBeDisabled();
  }
  await page.evaluate(() => (window as any).Alpine.store('pool').setBodyPump('spa', true));
  expect(toggled).toEqual([]);
});
