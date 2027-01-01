import { test, expect } from '@playwright/test';
import http from 'node:http';
import type { AddressInfo } from 'node:net';

/**
 * E2E — user/admin preferences (server-backed Settings).
 *
 * The preferences service is always present (it works in-memory even without
 * --preferences-file), so these run in the default mode.
 */

test('preferences API round-trips and validates', async ({ request }) => {
  const get1 = await request.get('/api/preferences');
  expect(get1.ok()).toBeTruthy();
  const before = await get1.json();
  expect(before).toHaveProperty('alert');
  expect(before).toHaveProperty('history');

  // A valid partial update applies...
  const put = await request.put('/api/preferences', { data: { alert: { salt_low_ppm: 2900 } } });
  expect(put.ok()).toBeTruthy();

  const after = await (await request.get('/api/preferences')).json();
  expect(after.alert.salt_low_ppm).toBe(2900);

  // ...and an out-of-range value is rejected (whole request).
  const bad = await request.put('/api/preferences', { data: { alert: { salt_low_ppm: 99999 } } });
  expect(bad.status()).toBe(400);

  // The rejected value did not change anything.
  const unchanged = await (await request.get('/api/preferences')).json();
  expect(unchanged.alert.salt_low_ppm).toBe(2900);
});

test('label override produces a display_label on the buttons endpoint', async ({ request }) => {
  const buttons = (await (await request.get('/api/equipment/buttons')).json()).buttons;
  test.skip(!Array.isArray(buttons) || buttons.length === 0, 'no devices discovered in this fixture');

  const target = buttons.find((b: any) => b.label);
  test.skip(!target, 'no labelled device');
  const canonical = target.label;

  const put = await request.put('/api/preferences', { data: { label_overrides: { [canonical]: 'My Renamed Device' } } });
  expect(put.ok()).toBeTruthy();

  const after = (await (await request.get('/api/equipment/buttons')).json()).buttons;
  const renamed = after.find((b: any) => b.label === canonical);
  expect(renamed.display_label).toBe('My Renamed Device');
  expect(renamed.label).toBe(canonical); // canonical label unchanged

  // Clearing the override -> display_label falls back to the canonical label.
  await request.put('/api/preferences', { data: { label_overrides: {} } });
  const cleared = (await (await request.get('/api/equipment/buttons')).json()).buttons;
  expect(cleared.find((b: any) => b.label === canonical).display_label).toBe(canonical);
});

test('Settings shows the stored values, so that Save does not reset them', async ({ page, request }) => {
  const url = 'https://example.com/hooks/aqualink';
  await request.put('/api/preferences', { data: { alert: { webhook_url: url } } });
  try {
    await page.goto('/');
    await page.locator('.nav-link', { hasText: 'Settings' }).click();
    await expect(page.locator('#pref-webhook')).toHaveValue(url);

    const sysCard = page.locator('.settings-card', { hasText: 'System Preferences' });
    await sysCard.getByRole('button', { name: 'Save', exact: true }).click();
    await expect(sysCard.getByText('Saved ✓')).toBeVisible({ timeout: 5_000 });
    const after = await (await request.get('/api/preferences')).json();
    expect(after.alert.webhook_url).toBe(url);
  } finally {
    await request.put('/api/preferences', { data: { alert: { webhook_url: '' } } });
  }
});

test('Settings view shows and saves server preferences', async ({ page }) => {
  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Settings' }).click();

  await expect(page.getByText('System Preferences')).toBeVisible();

  // Temperature units live in the Appearance card and apply instantly on
  // change (no Save button) — wait for the PUT that the change fires.
  const appearanceCard = page.locator('.settings-card', { hasText: 'Appearance' });
  const unitsPut = page.waitForResponse(
    (r) => r.url().includes('/api/preferences') && r.request().method() === 'PUT',
  );
  await appearanceCard.locator('#pref-units').selectOption('Fahrenheit');
  expect((await unitsPut).ok()).toBeTruthy();

  // The change is reflected by the API.
  const prefs = await (await page.request.get('/api/preferences')).json();
  expect(prefs.temperature_units).toBe('Fahrenheit');

  // The System Preferences card batch-saves the alert/history fields via its
  // Save button and confirms with a "Saved" flash.
  const sysCard = page.locator('.settings-card', { hasText: 'System Preferences' });
  await sysCard.locator('#pref-retention').fill('120');
  await sysCard.getByRole('button', { name: 'Save', exact: true }).click();
  await expect(sysCard.getByText('Saved ✓')).toBeVisible({ timeout: 5_000 });

  const after = await (await page.request.get('/api/preferences')).json();
  expect(after.history.retention_days).toBe(120);
});

test('Settings sends a test alert to an ntfy topic and shows the result', async ({ page, request }) => {
  // A stand-in for the ntfy server. The application, not the browser, sends to it.
  const received: { headers: http.IncomingHttpHeaders; body: string }[] = [];
  let status = 200;
  const server = http.createServer((req, res) => {
    let body = '';
    req.on('data', (chunk) => { body += chunk; });
    req.on('end', () => {
      received.push({ headers: req.headers, body });
      res.writeHead(status, { 'Content-Length': '0', Connection: 'close' });
      res.end();
    });
  });
  await new Promise<void>((resolve) => { server.listen(0, '127.0.0.1', resolve); });

  try {
    await page.goto('/');
    await page.locator('.nav-link', { hasText: 'Settings' }).click();

    await page.locator('#pref-webhook').fill(`http://127.0.0.1:${(server.address() as AddressInfo).port}/pool`);
    await page.locator('#pref-webhook-format').selectOption('ntfy');
    await page.locator('#pref-webhook-auth').fill('Bearer tk_e2e');
    await page.getByRole('button', { name: 'Save and send test' }).click();

    await expect(page.getByText('The webhook server received the test.')).toBeVisible({ timeout: 15_000 });
    // The app can send a real alert at the same time: the replay ends, and serial data stops.
    const tests = received.filter((message) => message.body.includes('test notification'));
    expect(tests).toHaveLength(1);
    expect(tests[0].headers.authorization).toBe('Bearer tk_e2e');
    expect(tests[0].headers.title).toBeTruthy();
    expect(tests[0].body).not.toContain('{');

    // The secret is stored but never returned.
    await expect(page.locator('#pref-webhook-auth')).toHaveValue('');
    const prefs = await (await request.get('/api/preferences')).json();
    expect(prefs.alert.webhook_authorization_set).toBe(true);
    expect(JSON.stringify(prefs)).not.toContain('tk_e2e');

    // A refusal by the server is reported with its status.
    status = 403;
    await page.getByRole('button', { name: 'Save and send test' }).click();
    await expect(page.getByText('The webhook server refused the test (HTTP 403).')).toBeVisible({ timeout: 15_000 });

    await page.getByRole('button', { name: 'Remove authorization' }).click();
    await expect(page.getByRole('button', { name: 'Remove authorization' })).toBeHidden();
  } finally {
    await request.put('/api/preferences', { data: { alert: { webhook_url: '', webhook_format: 'json', webhook_authorization: '' } } });
    server.close();
  }
});

test('the Tracy profiler switch starts and stops the profiler without a restart', async ({ page, request }) => {
  const profiling = async () => (await request.get('/api/diagnostics/profiling')).json();
  test.skip(!(await profiling()).available.includes('tracy'), 'this build has no Tracy');

  try {
    await page.goto('/');
    await page.locator('.nav-link', { hasText: 'Settings' }).click();
    const tracySwitch = page.getByTestId('tracy-switch');
    await expect(tracySwitch).not.toBeChecked();

    await tracySwitch.click();
    await expect.poll(async () => (await profiling()).running).toBe(true);
    await expect(tracySwitch).toBeChecked();
    expect((await (await request.get('/api/preferences')).json()).tracy).toBe(true);

    await tracySwitch.click();
    await expect.poll(async () => (await profiling()).running).toBe(false);
    await expect(tracySwitch).not.toBeChecked();
  } finally {
    await request.put('/api/preferences', { data: { tracy: null } });
  }
});

test('the optional sensors for home apps are off by default, and a choice is saved and reaches the bridge', async ({ page, request }) => {
  const selected = async () => (await (await request.get('/api/equipment')).json()).configuration.matter_sensors;
  expect(await selected()).toEqual([]);
  try {
    await page.goto('/#settings');
    const choices = page.getByTestId('matter-sensors').getByRole('checkbox');
    await expect(choices).toHaveCount(4);
    const freeze = page.getByTestId('matter-sensors').getByRole('checkbox', { name: 'Freeze protection' });
    await expect(freeze).not.toBeChecked();
    await freeze.check();
    await expect.poll(selected).toEqual(['freeze_protection']);

    await page.reload();
    await expect(freeze).toBeChecked();
    await freeze.uncheck();
    await expect.poll(selected).toEqual([]);

    // A change that the server refuses does not stay on the screen.
    await page.route('**/api/preferences', (route) => route.fulfill({ status: 403, json: { error: 'no' } }));
    await freeze.click();
    await expect(page.getByTestId('matter-sensors').locator('.trends-error')).toBeVisible();
    await expect(freeze).not.toBeChecked();

    const bad = await request.put('/api/preferences', { data: { matter_sensors: ['ph'] } });
    expect(bad.status()).toBe(400);
    expect((await bad.json()).code).toBe('invalid_matter_sensors');
  } finally {
    await request.put('/api/preferences', { data: { matter_sensors: [] } });
  }
});
