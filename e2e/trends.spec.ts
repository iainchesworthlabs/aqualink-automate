import { test, expect } from '@playwright/test';

/**
 * E2E — Trends / history view (WS2).
 *
 * Two modes, selected by AQUALINK_HISTORY_DB in playwright.config.ts:
 *   - default (no history db): the Trends view shows a graceful "disabled"
 *     message (the /api/history/series 503 path).
 *   - history enabled: the replayed AquaRite salt reading is recorded, so the
 *     Trends view lists at least one series and draws the chart canvas.
 */

const HISTORY_ENABLED = !!process.env.AQUALINK_HISTORY_DB;

// The service worker proxies /api fetches (respondWith(fetch(...))), and
// Playwright cannot route SW-originated requests — block it so the
// display-units test's history-API stubs actually intercept.
test.use({ serviceWorkers: 'block' });

test('Trends shows a disabled message when history is off', async ({ page }) => {
  test.skip(HISTORY_ENABLED, 'history is enabled in this run');

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Trends' }).click();
  await expect(page.getByText(/History recording is disabled/i)).toBeVisible();
});

test('Trends temperatures follow the Fahrenheit display-units preference', async ({ page, request }) => {
  // The replay fixture records no temperature series, so stub the history API
  // with synthetic °C points; the view converts at display time.
  const now = Math.floor(Date.now() / 1000);
  await page.route('**/api/history/series*', async (route) => {
    const url = new URL(route.request().url());
    if (!url.searchParams.get('key')) {
      await route.fulfill({ json: [{ key: 'temp/pool', unit: 'C', label: '', count: 3, first_ts: now - 600, last_ts: now }] });
      return;
    }
    await route.fulfill({ json: { points: [
      { ts: now - 600, value: 26 }, { ts: now - 300, value: 27 }, { ts: now, value: 28 },
    ], summary: { min: 26, max: 28, avg: 27 } } });
  });

  const put = await request.put('/api/preferences', { data: { temperature_units: 'Fahrenheit' } });
  expect(put.ok()).toBeTruthy();
  try {
    await page.goto('/');
    await page.locator('.nav-link', { hasText: 'Trends' }).click();

    // Chip (currentLabel) and stat strip both flow through _fmt: 28 °C → 82.4 °F.
    await expect(page.locator('.trends-chip-val').first()).toHaveText(/82\.4.*°F/, { timeout: 15_000 });
    await expect(page.locator('.trends-stat-value').first()).toHaveText(/82\.4.*°F/);
    // min 26 °C → 78.8 °F inside the min/max/avg template.
    await expect(page.locator('.trends-stat-sub').first()).toContainText(/78\.8.*°F/);
  } finally {
    await request.put('/api/preferences', { data: { temperature_units: 'Celsius' } });
  }
});

test('Trends shows a year of runtime and exports the selected series', async ({ page }) => {
  const now = Math.floor(Date.now() / 1000);
  const day = 86_400;
  let exported: URL | null = null;
  await page.route('**/api/history/series*', async (route) => {
    const url = new URL(route.request().url());
    if (!url.searchParams.get('key')) {
      await route.fulfill({ json: [
        { key: 'temp/pool', unit: 'C', label: '', count: 2, first_ts: now - 300 * day, last_ts: now, last_value: 28 },
        // Switched on two days ago and still on, so it has no change in the last 24 hours.
        { key: 'device/pump', unit: 'state', label: 'Filter Pump', count: 1, first_ts: now - 2 * day, last_ts: now - 2 * day, last_value: 1 },
      ] });
      return;
    }
    const from = Number(url.searchParams.get('from'));
    await route.fulfill({ json: url.searchParams.get('key') === 'device/pump'
      ? { points: from < now - 2 * day ? [{ ts: now - 2 * day, value: 1 }] : [], initial: from < now - 2 * day ? null : 1, on_seconds: Math.min(now - from, 2 * day) }
      : { points: [{ ts: now - 60, value: 27 }], summary: { min: 11, max: 34, avg: 26 } } });
  });
  await page.route('**/api/history/export*', async (route) => {
    exported = new URL(route.request().url());
    await route.fulfill({ contentType: 'text/csv', body: 'time_utc,series,name,value,unit\r\n' });
  });

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Trends' }).click();
  await page.locator('.trends-chip', { hasText: 'Filter Pump' }).click();

  const pump = page.locator('.trends-stat', { hasText: 'Filter Pump' });
  await expect(pump.locator('.trends-stat-value')).toHaveText('100%');

  await page.locator('.trends-range-btn', { hasText: '1y' }).click();
  await expect(pump.locator('.trends-stat-value')).toHaveText('1%');
  // The extremes come from the server, not from the averaged points.
  await expect(page.locator('.trends-stat', { hasText: 'Pool' }).locator('.trends-stat-sub')).toContainText('34');

  const download = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Export CSV' }).click();
  expect((await download).suggestedFilename()).toMatch(/^aqualink-history-\d{4}-\d\d-\d\d\.csv$/);
  expect(exported!.searchParams.getAll('key')).toEqual(['temp/pool', 'device/pump']);
  expect(Number(exported!.searchParams.get('to')) - Number(exported!.searchParams.get('from'))).toBe(365 * day);
  // Samples are not kept for a year; hourly summaries are.
  expect(exported!.searchParams.get('resolution')).toBe('hour');
});

test('Trends lists the recorded alerts and loads older ones', async ({ page }) => {
  const now = Math.floor(Date.now() / 1000);
  await page.route('**/api/history/series*', (route) => route.fulfill({ json: [] }));
  await page.route('**/api/alerts*', async (route) => {
    const older = new URL(route.request().url()).searchParams.has('before');
    // A full first page (20 rows) makes the view offer the older ones.
    const first = [
      { condition: 'device_lost_comms', state: 'raised', raised_ts: now - 60, cleared_ts: null, detail: '',
        params: { devices: [{ kind: 'chlorinator', id: '0x50' }] } },
      { condition: 'service_mode', state: 'unknown', raised_ts: now - 90, cleared_ts: null, detail: '', params: { mode: 'Service' } },
      ...Array.from({ length: 18 }, (_, i) => ({
        condition: 'salt_low', state: 'cleared', raised_ts: now - 10_000 * (i + 1), cleared_ts: now - 10_000 * (i + 1) + 7500,
        detail: '', params: { salt_ppm: 2400, threshold_ppm: 2600 },
      })),
    ];
    const last = first.at(-1);
    await route.fulfill({ json: {
      active: [], history_enabled: true,
      events: older ? [last, { ...last, condition: 'serial_comms_loss', raised_ts: now - 900_000, cleared_ts: now - 899_000, params: { timeout_seconds: 60 } }] : first,
    } });
  });

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Trends' }).click();

  const rows = page.locator('.trends-alert');
  await expect(rows).toHaveCount(20);
  await expect(rows.nth(0)).toContainText('Device not responding');
  await expect(rows.nth(0)).toContainText('No reply from: Chlorinator (0x50)');
  await expect(rows.nth(0)).toContainText('Active since');
  await expect(rows.nth(1)).toContainText('end not recorded');
  await expect(rows.nth(2)).toContainText('lasted 2h 5m');

  // The page boundary repeats a row; it must be listed once.
  await page.getByRole('button', { name: 'Show older alerts' }).click();
  await expect(rows).toHaveCount(21);
  await expect(rows.last()).toContainText('Serial comms lost');
  await expect(page.getByRole('button', { name: 'Show older alerts' })).toBeHidden();
});

test('Trends lists and plots variable-speed pump readings', async ({ page }) => {
  // The replay fixture has no variable-speed pump, so stub the history API.
  const now = Math.floor(Date.now() / 1000);
  const pump = 'pump/4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b90';
  const units: Record<string, string> = { rpm: 'rpm', power: 'W', flow: 'gpm' };
  await page.route('**/api/history/series*', async (route) => {
    const key = new URL(route.request().url()).searchParams.get('key');
    if (!key) {
      await route.fulfill({ json: Object.entries(units).map(([reading, unit]) => (
        { key: `${pump}/${reading}`, unit, label: 'Main Pump', count: 2, first_ts: now - 600, last_ts: now })) });
      return;
    }
    await route.fulfill({ json: { points: [{ ts: now - 600, value: 1200 }, { ts: now, value: 2750 }] } });
  });

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Trends' }).click();

  const speedChip = page.locator('.trends-chip', { hasText: 'Main Pump · Speed' });
  await expect(speedChip).toBeVisible({ timeout: 15_000 });
  await expect(page.locator('.trends-chip')).toHaveCount(3);

  // Pump series start unselected; the panel is added when one is chosen.
  const canvas = page.locator('.trends-chart-card canvas');
  const heightBefore = (await canvas.boundingBox())!.height;
  await speedChip.click();
  await expect(speedChip.locator('.trends-chip-val')).toHaveText(/2,750 rpm/);
  await expect.poll(async () => (await canvas.boundingBox())!.height).toBeGreaterThan(heightBefore);
});

test('Trends lists series and renders the chart when history is on', async ({ page }) => {
  test.skip(!HISTORY_ENABLED, 'history is disabled in this run');

  await page.goto('/');

  // Give the replayed AquaRite salt reading time to be recorded (a chemistry
  // event -> chem/salt_ppm sample), then open the Trends view.
  await page.waitForTimeout(4000);
  await page.locator('.nav-link', { hasText: 'Trends' }).click();

  // At least one metric chip appears and the chart canvas is present.
  await expect(page.locator('.trends-chip').first()).toBeVisible({ timeout: 15_000 });
  await expect(page.locator('.trends-chart-card canvas')).toBeVisible();
});

test('the energy API answers with the known devices when history is on', async ({ request }) => {
  test.skip(!HISTORY_ENABLED, 'history is disabled in this run');

  const resp = await request.get('/api/energy');
  expect(resp.ok()).toBeTruthy();
  const body = await resp.json();
  expect(body.enabled).toBe(false);
  expect(body.today).toMatch(/^\d{4}-\d{2}-\d{2}$/);
  expect(Array.isArray(body.devices)).toBe(true);

  const bad = await request.get('/api/energy?from=2026-02-30');
  expect(bad.status()).toBe(400);
  expect((await bad.json()).code).toBe('invalid_date_range');
});

test('Trends time labels sit at the times they name', async ({ page }) => {
  const now = Math.floor(Date.now() / 1000);
  await page.route('**/api/history/series*', async (route) => {
    const key = new URL(route.request().url()).searchParams.get('key');
    await route.fulfill({ json: key
      ? { points: [{ ts: now - 60, value: 27 }], summary: { min: 27, max: 27, avg: 27 } }
      : [{ key: 'temp/pool', unit: 'C', label: '', count: 1, first_ts: now - 60, last_ts: now, last_value: 27 }] });
  });
  // Record where the chart writes each label.
  await page.addInitScript(() => {
    const drawn: Array<[string, number]> = [];
    (window as any).__drawn = drawn;
    const fillText = CanvasRenderingContext2D.prototype.fillText;
    CanvasRenderingContext2D.prototype.fillText = function (text: string, x: number, y: number, ...rest: any[]) {
      drawn.push([String(text), x]);
      return (fillText as any).call(this, text, x, y, ...rest);
    };
  });

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Trends' }).click();
  await expect(page.locator('.trends-chip-val').first()).toHaveText(/27/, { timeout: 15_000 });

  const day = 86_400;
  const ranges: Array<[number, Array<[string, number]>]> = [
    [21_600, [['4h', 14_400], ['2h', 7_200]]],
    [7 * day, [['5d', 5 * day], ['3d', 3 * day], ['1d', day]]],
    [30 * day, [['21d', 21 * day], ['14d', 14 * day], ['7d', 7 * day]]],
    [365 * day, [['270d', 270 * day], ['180d', 180 * day], ['90d', 90 * day]]],
  ];
  const buttons = page.locator('.trends-range-btn');
  for (const [seconds, labels] of ranges) {
    const first = labels[0][0];
    // Clear the record, then choose the range whose axis carries these labels.
    await page.evaluate(() => { (window as any).__drawn.length = 0; });
    await buttons.nth([3_600, 21_600, day, 7 * day, 30 * day, 90 * day, 365 * day].indexOf(seconds)).click();
    await expect.poll(() => page.evaluate((l) => (window as any).__drawn.some((d: [string, number]) => d[0] === l), first)).toBe(true);

    const drawn: Array<[string, number]> = await page.evaluate(() => (window as any).__drawn);
    const at = (label: string) => drawn.findLast((d) => d[0] === label)![1];
    const right = at('now');
    const perSecond = (right - at(first)) / labels[0][1];
    // The left edge is the start of the range, so the scale comes from its own label.
    const left = at(seconds >= day ? `${seconds / day}d` : `${seconds / 3600}h`);
    expect(perSecond).toBeCloseTo((right - left) / seconds, 6);
    for (const [label, ago] of labels) expect(at(label)).toBeCloseTo(right - ago * perSecond, 0);
  }
});
