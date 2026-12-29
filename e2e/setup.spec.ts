import { createServer, type AddressInfo, type Server, type Socket } from 'node:net';

import { test, expect } from '@playwright/test';

/**
 * E2E — guided setup of a new installation (AQUALINK_SETUP=enabled).
 *
 * The app starts with a serial port that does not exist. A local TCP server plays
 * the network adapter of a pool controller: it repeats a probe message of the
 * controller and records everything that it receives.
 */

const PROBE = Buffer.from([0x10, 0x02, 0x40, 0x00, 0x52, 0x10, 0x03]);

test.describe.configure({ mode: 'serial' });

test.describe('guided setup', () => {
  let adapter: Server;
  let address: string;
  let received = 0;

  test.beforeAll(async () => {
    adapter = createServer((socket: Socket) => {
      const timer = setInterval(() => socket.write(PROBE), 20);
      socket.on('data', (data) => { received += data.length; });
      socket.on('error', () => { /* the app closes the connection after a test */ });
      socket.on('close', () => clearInterval(timer));
    });
    await new Promise<void>((resolve) => { adapter.listen(0, '127.0.0.1', resolve); });
    address = `127.0.0.1:${(adapter.address() as AddressInfo).port}`;
  });

  test.afterAll(() => { adapter.close(); });

  test('opens by itself, tests the connection without sending, and saves the setup', async ({ page, request }) => {
    await page.goto('/');
    const overlay = page.locator('#setup-overlay');
    await expect(overlay).toBeVisible();
    await expect(overlay).toContainText('The connection does not operate');

    // A port that does not exist.
    await overlay.locator('#setup-port-name').fill('/dev/aqualink-e2e-no-such-port');
    await overlay.locator('#setup-test').click();
    await expect(overlay.locator('.setup-test-result')).toContainText('The port does not open');

    // The network adapter.
    await overlay.getByText('Network adapter', { exact: true }).click();
    await overlay.locator('#setup-address').fill(address);
    await overlay.locator('#setup-transport').selectOption('raw');
    await overlay.locator('#setup-test').click();
    await expect(overlay.locator('.setup-test-result')).toContainText('The connection is correct');
    expect(received, 'the connection test only listens').toBe(0);

    // Control stays off until the user turns it on.
    await overlay.locator('#setup-next').click();
    await expect(overlay.locator('#setup-control-on')).not.toBeChecked();
    await overlay.locator('#setup-next').click();

    // An incomplete MQTT setup cannot be saved.
    await overlay.locator('#setup-mqtt').check();
    await overlay.locator('#setup-mqtt-host').fill('');
    await overlay.locator('#setup-next').click();
    await expect(overlay.locator('#setup-save')).toBeDisabled();
    await overlay.getByRole('button', { name: 'Back' }).click();
    await overlay.locator('#setup-mqtt-host').fill('broker.test');

    // MQTT and Matter together are possible, with a warning about duplicate devices.
    const warning = overlay.locator('#setup-duplicate-warning');
    await expect(overlay.locator('#setup-matter')).toBeChecked();
    await expect(warning).toBeHidden();
    await overlay.getByText('Home Assistant discovery', { exact: true }).click();
    await expect(warning).toBeVisible();
    await overlay.locator('#setup-matter').uncheck();
    await expect(warning).toBeHidden();
    await overlay.locator('#setup-next').click();

    await expect(overlay.locator('.setup-summary')).toContainText(address);
    await overlay.locator('#setup-save').click();
    await expect(overlay.locator('#setup-saved')).toBeVisible();

    const status = await (await request.get('/api/setup')).json();
    expect(status.restart_required).toBe(true);
    expect(status.settings.connection).toEqual({ type: 'network', remote_serial_port: address, transport: 'raw' });
    expect(status.settings.emulation.enabled).toBe(false);
    expect(status.settings.mqtt).toMatchObject({ enabled: true, host: 'broker.test', port: 1883, home_assistant: true });
    expect(status.settings.matter).toEqual({ enabled: false });
  });

  test('a saved setup shows the restart notice and can be opened from Settings', async ({ page }) => {
    await page.goto('/');
    await expect(page.locator('#setup-banner')).toContainText('restart the app');
    await expect(page.locator('#setup-overlay')).toBeHidden();

    await page.locator('.nav-link', { hasText: 'Settings' }).click();
    await page.locator('#settings-open-setup').click();
    await expect(page.locator('#setup-address')).toHaveValue(address);
    await page.keyboard.press('Escape');
    await expect(page.locator('#setup-overlay')).toBeHidden();
  });
});
