import { test, expect } from '@playwright/test';

/**
 * E2E — Schedules / scheduler (WS4).
 *
 * Selected by AQUALINK_SCHEDULES_FILE in playwright.config.ts:
 *   - default: the Schedules view shows a graceful "disabled" message.
 *   - scheduler enabled: schedule CRUD works (the engine firing a command may
 *     503 in replay mode — that is accepted; we assert the CRUD itself).
 */

const SCHEDULER_ENABLED = !!process.env.AQUALINK_SCHEDULES_FILE;

test('Schedules shows a disabled message when the scheduler is off', async ({ page }) => {
  test.skip(SCHEDULER_ENABLED, 'scheduler is enabled in this run');

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await expect(page.getByText(/App scheduler disabled/i)).toBeVisible();
});

test('Schedule CRUD works when the scheduler is on', async ({ page, request }) => {
  test.skip(!SCHEDULER_ENABLED, 'scheduler is disabled in this run');

  // Reject an invalid schedule (bad time).
  const bad = await request.post('/api/schedules', {
    data: { name: 'bad', days_of_week: 1, time_local: '99:99', action: { type: 'button_toggle', target: 'Pool Pump' } },
  });
  expect(bad.status()).toBe(400);

  // Create a valid schedule; the server assigns the uuid.
  const createResp = await request.post('/api/schedules', {
    data: {
      name: 'E2E schedule',
      enabled: true,
      days_of_week: 127,
      time_local: '06:30',
      action: { type: 'button_toggle', target: 'Pool Pump' },
    },
  });
  expect(createResp.status()).toBe(201);
  const created = await createResp.json();
  expect(created.uuid).toBeTruthy();

  // It appears in the list...
  const listResp = await request.get('/api/schedules');
  expect(listResp.ok()).toBeTruthy();
  const list = await listResp.json();
  expect(list.some((s: { uuid: string }) => s.uuid === created.uuid)).toBeTruthy();

  // ...and the Schedules view renders the row.
  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await expect(page.locator('.sched-name', { hasText: 'E2E schedule' })).toBeVisible({ timeout: 10_000 });

  // Delete it.
  const delResp = await request.delete(`/api/schedules/${created.uuid}`);
  expect(delResp.status()).toBe(204);
});

test('One-off and sunset schedules can be created in the form', async ({ page, request }) => {
  test.skip(!SCHEDULER_ENABLED, 'scheduler is disabled in this run');

  await request.put('/api/preferences', { data: { location: null } });
  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();

  const fill = async (name: string, trigger: string) => {
    await page.getByRole('button', { name: 'New schedule' }).click();
    await page.getByPlaceholder('Example: Morning filtration').fill(name);
    await page.locator('#sched-trigger').selectOption(trigger);
    // A setpoint needs no device, which keeps the test independent of the fixture.
    await page.locator('.sched-form-card select').filter({ hasText: 'Pool setpoint' }).selectOption('pool_setpoint');
    await page.locator('.sched-action-value').fill('80');
  };
  const row = (name: string) => page.locator('.sched-row', { hasText: name });

  await fill('E2E party', 'once');
  await page.locator('#sched-date').fill('2099-12-31');
  await page.getByRole('button', { name: 'Save schedule' }).click();
  await expect(row('E2E party')).toContainText('Once, Dec 31, 2099');

  await fill('E2E dusk', 'sun');
  await page.locator('#sched-offset').fill('-15');
  await page.getByRole('button', { name: 'Save schedule' }).click();
  await expect(row('E2E dusk')).toContainText('15 min before Sunset');
  await expect(row('E2E dusk')).toContainText('set the pool location in Settings');

  // With a location the schedule gets a time; toggling must keep the trigger.
  await request.put('/api/preferences', { data: { location: { latitude: -37.81, longitude: 144.96 } } });
  await page.reload();
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await expect(row('E2E dusk').locator('.sched-time')).toHaveText(/^\d\d:\d\d$/);
  await row('E2E dusk').getByRole('switch').click();
  await expect(row('E2E dusk').getByRole('switch')).toHaveAttribute('aria-checked', 'false');

  // Settings must show the stored location, or saving there would clear it.
  await page.locator('.nav-link', { hasText: 'Settings' }).click();
  await expect(page.locator('#pref-latitude')).toHaveValue('-37.81');

  const list: { uuid: string; name: string; trigger?: { type: string } }[] = await (await request.get('/api/schedules')).json();
  expect(list.find((s) => s.name === 'E2E dusk')?.trigger?.type).toBe('sun');
  for (const s of list) { await request.delete(`/api/schedules/${s.uuid}`); }
  await request.put('/api/preferences', { data: { location: null } });
});

test('Conditions and thresholds can be created in the form', async ({ page, request }) => {
  test.skip(!SCHEDULER_ENABLED, 'scheduler is disabled in this run');

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();

  await page.getByRole('button', { name: 'New schedule' }).click();
  await page.getByPlaceholder('Example: Morning filtration').fill('E2E threshold');
  await page.locator('#sched-trigger').selectOption('threshold');
  const threshold = page.locator('#sched-threshold');
  await threshold.locator('select').first().selectOption('salt');
  await expect(threshold.locator('.sched-unit')).toHaveText('ppm');
  await threshold.locator('select').nth(1).selectOption('below');
  await threshold.locator('input').fill('2700');
  await page.getByRole('button', { name: 'Add condition' }).click();
  await page.locator('#sched-conditions input').fill('18');
  await page.locator('.sched-form-card select').filter({ hasText: 'Pool setpoint' }).selectOption('pool_setpoint');
  await page.locator('.sched-action-value').fill('80');
  await page.getByRole('button', { name: 'Save schedule' }).click();

  const row = page.locator('.sched-row', { hasText: 'E2E threshold' });
  await expect(row).toContainText('When Salt below 2,700 ppm');
  await expect(row).toContainText('only if Air temperature above 18');

  // Toggling and re-saving must keep both.
  await row.getByRole('switch').click();
  await expect(row.getByRole('switch')).toHaveAttribute('aria-checked', 'false');
  await row.getByRole('button', { name: 'Edit' }).click();
  await page.getByRole('button', { name: 'Save schedule' }).click();
  await expect(row).toContainText('only if Air temperature above 18');

  const list: { uuid: string; trigger: object; conditions: object[] }[] = await (await request.get('/api/schedules')).json();
  expect(list[0].trigger).toMatchObject({ type: 'threshold', reading: 'salt', op: 'below', value: 2700, unit: 'ppm', margin: 100, hold_minutes: 5 });
  expect(list[0].conditions).toHaveLength(1);
  for (const s of list) { await request.delete(`/api/schedules/${s.uuid}`); }
});

test('A scene keeps the order of its actions', async ({ page, request }) => {
  test.skip(!SCHEDULER_ENABLED, 'scheduler is disabled in this run');

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await page.getByRole('button', { name: 'New schedule' }).click();
  await page.getByPlaceholder('Example: Morning filtration').fill('E2E scene');
  await page.getByRole('button', { name: 'Add action' }).click();

  const actions = page.locator('.sched-action');
  await actions.nth(0).locator('select').first().selectOption('heater_on');
  await actions.nth(0).locator('.sched-action-heater').selectOption('spa');
  await actions.nth(1).locator('select').first().selectOption('spa_setpoint');
  await actions.nth(1).locator('.sched-action-value').fill('38');
  await actions.nth(1).getByRole('button', { name: 'Move up' }).click();
  await expect(actions.nth(1).locator('.sched-action-heater')).toHaveValue('spa');
  await page.getByRole('button', { name: 'Save schedule' }).click();

  const row = page.locator('.sched-row', { hasText: 'E2E scene' });
  await expect(row).toContainText('Spa setpoint: 38, Turn heater ON: Spa heater');

  await row.getByRole('button', { name: 'Edit' }).click();
  await page.getByRole('button', { name: 'Save schedule' }).click();
  await expect(row).toBeVisible();

  const list: { uuid: string; actions: object[] }[] = await (await request.get('/api/schedules')).json();
  expect(list[0].actions).toEqual([{ type: 'spa_setpoint', value: 38 }, { type: 'heater_on', target: 'spa' }]);
  for (const s of list) { await request.delete(`/api/schedules/${s.uuid}`); }
});

test('Controller-schedule write route is wired with the command dispatcher', async ({ request }) => {
  // Regression (app wiring, aqualink-automate.cpp): RunApplication must hand the
  // /api/controller/schedules write handler the app's live ICommandDispatcher. A wiring
  // regression that leaves the route with a null dispatcher makes RequireCommandDispatcher
  // answer 503 with the plain-text sentinel "Command dispatcher not available" for EVERY
  // write, before any body/feasibility check. With the dispatcher wired the request instead
  // reaches the real handler (a JSON queued/rejected result, or a 400 not-representable), so
  // the sentinel is an exact discriminator for the wiring — independent of whether an emulated
  // controller is present (this run boots --jandy-disable-emulation, so no device accepts the
  // write; that is fine, we assert only that the dispatcher gate was passed).
  //
  // Not gated on the app scheduler: the controller store and dispatcher are always registered.

  // The read store is always registered, so the collection route is reachable.
  const getResp = await request.get('/api/controller/schedules');
  expect(getResp.status()).toBe(200);

  // A write must get PAST the null-dispatcher gate into the real handler.
  const postResp = await request.post('/api/controller/schedules', {
    data: { target: 'Pool Pump', days_of_week: 127, on_local: '08:00', off_local: '10:00' },
  });
  expect(await postResp.text()).not.toContain('Command dispatcher not available');
});

test.describe('Equal names', () => {
  // The app's service worker would otherwise make the requests, out of reach of page.route().
  test.use({ serviceWorkers: 'block' });

  test('a schedule selects one of two auxiliaries with the same name by its id', async ({ page }) => {
    test.skip(!SCHEDULER_ENABLED, 'scheduler is disabled in this run');
    const saved: any[] = [];
    const left = '11111111-1111-4111-8111-111111111111';
    const right = '22222222-2222-4222-8222-222222222222';
    await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons: [
      { id: left, label: 'Swim Jet', hardware_id: 'Aux2' },
      { id: right, label: 'Swim Jet', hardware_id: 'Aux3' },
    ] } }));
    await page.route('**/api/schedules', async (route) => {
      if (route.request().method() === 'POST') {
        saved.push({ ...route.request().postDataJSON(), uuid: 'one' });
        await route.fulfill({ status: 201, json: saved[0] });
        return;
      }
      await route.fulfill({ json: saved });
    });

    await page.goto('/');
    await page.locator('.nav-link', { hasText: 'Schedules' }).click();
    await page.getByRole('button', { name: 'New schedule' }).click();
    await page.locator('#sched-actions').getByLabel('Target device').first().selectOption('Swim Jet (Aux3)');
    await page.getByRole('button', { name: 'Save schedule' }).click();

    await expect.poll(() => saved.length).toBe(1);
    expect(saved[0].action).toEqual({ type: 'button_toggle', target: 'Swim Jet', target_id: right });
    await expect(page.locator('.sched-row', { hasText: 'Swim Jet (Aux3)' })).toBeVisible();
  });
});
