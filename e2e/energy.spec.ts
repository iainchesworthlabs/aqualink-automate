import { test, expect, Page } from '@playwright/test';

/**
 * E2E: estimated energy use (dashboard summary, Trends card, Settings card).
 *
 * The figures are stubbed, except in the test without a history database.
 * trends.spec.ts covers the real endpoint in the history-enabled run.
 */

// The service worker proxies /api fetches, which Playwright cannot intercept.
test.use({ serviceWorkers: 'block' });

const DEVICES = [
  { key: 'Filter Pump', label: 'Filter Pump', rated_watts: 1100, active: true },
  { key: 'Aux5', label: 'Pool Light', rated_watts: null, active: false },
];

function day(date: string, hours: number, complete: boolean) {
  const kwh = 1.1 * hours;
  const pump = { key: 'Filter Pump', label: 'Filter Pump', kwh, cost: kwh * 0.3, runtime_seconds: hours * 3600 };
  return { date, kwh, cost: pump.cost, observed_seconds: 86400, complete, devices: [pump] };
}

const ENERGY = {
  enabled: true, stored: true, currency: 'AUD', estimated_watts: 1100, total_kwh: 100, total_cost: 30,
  today: '2026-06-05', from: '2026-05-07', to: '2026-06-05',
  devices: DEVICES,
  // 3 June has no record at all; 2 June was only partly observed.
  days: [day('2026-06-01', 8, true), day('2026-06-02', 4, false), day('2026-06-04', 6, true), day('2026-06-05', 2, true)],
};

async function stubEnergy(page: Page, body: object) {
  await page.route('**/api/energy*', (route) => route.fulfill({ json: body }));
}

test('the dashboard shows the energy summary once a device has rated watts', async ({ page }) => {
  await stubEnergy(page, ENERGY);
  await page.goto('/');
  const summary = page.locator('.energy-summary');
  await expect(summary).toContainText('1,100 W');
  await expect(summary).toContainText('2.2 kWh');
  await expect(summary).toContainText('0.66');
  await summary.click();
  await expect(page.locator('.trends-view')).toBeVisible();
});

test('no cost is shown without a tariff, or for energy used before there was one', async ({ page }) => {
  const unpriced = ENERGY.days.map((d) => ({ ...d, cost: null, devices: d.devices.map((v) => ({ ...v, cost: null })) }));
  await page.route('**/api/history/series*', (route) => route.fulfill({ json: [] }));
  for (const currency of ['', 'AUD']) {
    await page.unroute('**/api/energy*');
    await stubEnergy(page, { ...ENERGY, currency, total_cost: null, days: unpriced });
    await page.goto('/#dashboard');
    await page.reload();
    await expect(page.locator('.energy-summary')).toContainText('2.2 kWh');
    await expect(page.getByText('Cost today')).toBeHidden();
    await page.goto('/#trends');
    await expect(page.locator('.energy-detail')).toContainText('2.2 kWh');
    await expect(page.locator('.energy-detail')).not.toContainText('$');
    await expect(page.locator('.energy-card .trends-stat-sub:visible')).toHaveCount(0);
  }
});

test('the dashboard has no energy summary when nothing is rated', async ({ page }) => {
  await stubEnergy(page, { ...ENERGY, enabled: false, days: [] });
  await page.goto('/');
  await expect(page.locator('.dash-view .section-title').first()).toBeVisible();
  await expect(page.locator('.energy-summary')).toBeHidden();
});

test('energy works without a history database, and the app says that the totals are not kept', async ({ page, request }) => {
  test.skip(!!process.env.AQUALINK_HISTORY_DB, 'this run has a history database');
  const note = /keeps the energy totals only until it restarts/;
  try {
    await request.put('/api/preferences', { data: { energy: { rated_watts: { 'Filter Pump': 1100 } } } });
    const body = await (await request.get('/api/energy')).json();
    expect(body).toMatchObject({ enabled: true, stored: false, total_cost: null });

    await page.goto('/#trends');
    await expect(page.locator('.energy-card')).toContainText(note);
    await expect(page.locator('.energy-card .trends-stats')).toBeVisible();
    await page.goto('/#settings');
    await expect(page.locator('#settings-energy')).toContainText(note);
    await expect(page.locator('#settings-energy').getByRole('button', { name: 'Save' })).toBeVisible();
  } finally {
    await request.put('/api/preferences', { data: { energy: { rated_watts: {} } } });
  }
});

test('Trends charts each day and explains the selected one', async ({ page }) => {
  await stubEnergy(page, ENERGY);
  await page.route('**/api/history/series*', (route) => route.fulfill({ json: [] }));
  await page.goto('/#trends');

  const card = page.locator('.energy-card');
  // One slot per calendar day of the period, recorded or not.
  await expect(card.locator('.energy-bar-slot')).toHaveCount(30);
  await expect(card.locator('.energy-bar.partial')).toHaveCount(1);
  await expect(card.locator('.trends-stat-value').nth(2)).toHaveText('22 kWh');

  const detail = card.locator('.energy-detail');
  await expect(detail).toContainText('2.2 kWh');
  await expect(detail).toContainText('Filter Pump');
  await expect(detail).toContainText('2h');

  const bars = card.locator('.energy-bars');
  await bars.focus();
  await bars.press('ArrowLeft');
  await bars.press('ArrowLeft');
  await expect(detail).toContainText('no data');
  await bars.press('ArrowLeft');
  await expect(detail).toContainText('There is no data for part of this day');
});

test('Settings saves rated watts and the tariff, and shows why a value is refused', async ({ page, request }) => {
  await stubEnergy(page, ENERGY);
  try {
    await page.goto('/#settings');
    const card = page.locator('#settings-energy');
    await card.getByLabel('Filter Pump').fill('1100');
    await card.locator('#energy-rate').fill('0.3');
    await card.getByRole('button', { name: 'Add a peak or off-peak rate' }).click();
    const tariff = card.locator('.energy-window');
    await tariff.getByRole('button', { name: 'Sun' }).click();
    await tariff.getByLabel('Rate per kWh').fill('0.45');

    await card.locator('#energy-currency').fill('AU');
    await card.getByRole('button', { name: 'Save' }).click();
    await expect(card.locator('.trends-error')).toContainText('three-letter code');

    await card.locator('#energy-currency').fill('aud');
    await card.getByRole('button', { name: 'Save' }).click();
    await expect(card.getByText('Saved ✓')).toBeVisible();
    await expect(card.locator('.trends-error')).toBeHidden();

    const prefs = await (await request.get('/api/preferences')).json();
    expect(prefs.energy).toEqual({
      currency: 'AUD', default_rate: 0.3,
      windows: [{ days_of_week: 63, start: '15:00', end: '21:00', rate: 0.45 }],
      rated_watts: { 'Filter Pump': 1100 },
    });
  } finally {
    await request.put('/api/preferences', { data: { energy: { currency: '', default_rate: 0, windows: [], rated_watts: {} } } });
  }
});
