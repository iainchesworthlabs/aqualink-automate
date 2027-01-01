import { test, expect } from '@playwright/test';

/**
 * Device diagnostics: GET /api/diagnostics/{emulated,actual}-devices always
 * respond (200) with a JSON array; any entries carry the shared
 * EmulatedDeviceDiagnostics shape (device_type/device_id + emulation flags).
 *
 * The Diagnostics page renders BOTH the "Emulated Devices" and "Actual Devices"
 * sections through the SAME shared deviceCard() component (the deviceGroups()
 * loop in index.html), so the two can never drift.
 */

for (const ep of ['emulated', 'actual'] as const) {
  test(`${ep}-devices endpoint responds with an array of device diagnostics`, async ({ request }) => {
    const resp = await request.get(`/api/diagnostics/${ep}-devices`);
    expect(resp.ok()).toBeTruthy();
    const json = await resp.json();
    expect(Array.isArray(json)).toBeTruthy();
    for (const dev of json) {
      expect(typeof dev.device_type).toBe('string');
      expect(typeof dev.device_id).toBe('string');
      expect(typeof dev.is_emulated).toBe('boolean');
      expect(typeof dev.emulation_suppressed).toBe('boolean');
    }
  });
}

test('Diagnostics page renders both device sections via the shared card', async ({ page }) => {
  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Diagnostics' }).click();

  for (const title of ['Emulated Devices', 'Actual Devices']) {
    // Each section is a .device-group whose .section-title carries the name; the
    // groups are always expanded in the redesign (no accordion toggle).
    const group = page.locator('.device-group', { hasText: title });
    await expect(group.locator('.section-title', { hasText: title })).toBeVisible({ timeout: 10_000 });
    await group.scrollIntoViewIfNeeded();

    // Either tailored device cards render (name + role from the shared component)
    // or the section's empty-state shows. The replay fixture may expose no
    // controller devices, so assert structurally rather than on a fixed count.
    const cards = group.locator('.device-mini-card');
    if ((await cards.count()) > 0) {
      await expect(cards.first().locator('.dmc-name')).toBeVisible();
      await expect(cards.first().locator('.dmc-role')).toBeVisible();
    } else {
      await expect(group.locator('p.text-muted')).toBeVisible();
    }
  }
});

test('the recorded chlorinator is an actual device', async ({ page }) => {
  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Diagnostics' }).click();

  // The recording is short: 30 s after its end, the app shows that the chlorinator does not reply.
  const chlorinator = page.locator('.device-group', { hasText: 'Actual Devices' }).locator('.device-mini-card', { hasText: 'Chlorinator' });
  await expect(chlorinator.locator('.dmc-summary')).toContainText(/SWG output: 40%.*3,200 ppm|No reply/, { timeout: 15_000 });
});

test.describe('Device names', () => {
  // page.route() does not see the requests that the service worker makes.
  test.use({ serviceWorkers: 'block' });

  test('tell an AqualinkTouch, an iAqualink and the equipment apart', async ({ page }) => {
    const iaq = (device_id: string, is_emulated: boolean, emulation_suppressed = false) => ({ device_type: 'IAQ', device_id, is_emulated, emulation_suppressed });
    await page.route('**/api/diagnostics/emulated-devices', (route) => route.fulfill({ json: [iaq('0x30', true), iaq('0xa1', true, true)] }));
    await page.route('**/api/diagnostics/actual-devices', (route) => route.fulfill({
      json: [iaq('0xa3', false), iaq('0x33', false), { device_type: 'Chlorinator', device_id: '0x50', is_emulated: false, emulation_suppressed: false, comms: 'Lost', readings: {}, silent_without_filter_pump: true },
        { device_type: 'Pump', device_id: '0x78', is_emulated: false, emulation_suppressed: false, comms: 'Active', readings: { rpm: 2500, watts: 1234 }, silent_without_filter_pump: false }],
    }));

    await page.goto('/');
    await page.locator('.nav-link', { hasText: 'Diagnostics' }).click();

    const names = (title: string) => page.locator('.device-group', { hasText: title }).locator('.dmc-name');
    await expect(names('Emulated Devices')).toHaveText(['AqualinkTouch panel', 'iAqualink']);
    await expect(names('Actual Devices')).toHaveText(['iAqualink', 'iAqualink (screens)', 'Chlorinator', 'Pump']);

    const chlorinator = page.locator('.device-mini-card', { hasText: 'Chlorinator' });
    await expect(chlorinator.locator('.dmc-summary')).toContainText('No reply');
    await expect(chlorinator.locator('.dmc-note')).toHaveCount(0);
    const pump = page.locator('.device-mini-card', { hasText: 'Pump' });
    await expect(pump.locator('.dmc-summary')).toHaveText('Speed: 2,500 rpm · Power: 1,234 W');
    await pump.click();
    await expect(page.locator('.diag-modal-name')).toHaveText('Pump');
  });
});

test('Diagnostics page asks for the capture list once, not in a loop', async ({ page }) => {
  let captureRequests = 0;
  page.on('request', (request) => {
    if (request.url().endsWith('/api/diagnostics/recording/captures')) { captureRequests += 1; }
  });

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Diagnostics' }).click();
  await expect.poll(() => captureRequests).toBeGreaterThan(0);
  await page.waitForTimeout(2_000);

  // The page reads the list when it opens. Nothing on a page at rest asks for it again.
  expect(captureRequests).toBe(1);
});

// Without an emulated OneTouch, the app does not compare the equipment with the panel model.
test.describe('Equipment validation', () => {
  // page.route() does not see the requests that the service worker makes.
  test.use({ serviceWorkers: 'block' });

  for (const [name, validation, expected, css] of [
    ['no result', undefined, 'Not done', ''],
    ['a good result', { passed: true, anomalies: [] }, 'Passed', 'val-ok'],
    ['a bad result', { passed: false, anomalies: ['x'] }, 'Failed', 'val-bad'],
  ] as const) {
    test(`System Health shows the equipment validation: ${name}`, async ({ page }) => {
      await page.route('**/api/health/detailed', (route) => route.fulfill({
        json: { status: 'ok', ready: true, uptime_seconds: 60, checks: { configuration: { status: 'ok', ready: true, equipment_validation: validation } } },
      }));

      await page.goto('/');
      await page.locator('.nav-link', { hasText: 'Diagnostics' }).click();
      const value = page.locator('.health-kv', { hasText: 'Validation' }).locator('span').last();
      await expect(value).toHaveText(expected);
      await expect(value).toHaveClass(css);
    });
  }
});
