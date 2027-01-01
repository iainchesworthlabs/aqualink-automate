import { test, expect, type Page } from '@playwright/test';

/**
 * E2E — controller programs on the Schedules page.
 *
 * The replay boots without an emulated panel, so no controller accepts a write. The controller
 * and app schedule endpoints are answered here by a small in-memory controller instead; the
 * server's side of each route has its own unit tests.
 */

// The app's service worker would otherwise make the requests, out of reach of page.route().
test.use({ serviceWorkers: 'block' });

// The page looks for the result of a panel request every three seconds.
const CONFIRM = { timeout: 15_000 };

type Program = { id: string; name: string; target: string; group: string; enabled: boolean; days_of_week: number; on_local: string; off_local: string; filtration_run?: boolean };

const pump: Program = { id: 'iaq-A-1', name: 'Filter Pump', target: 'Filter Pump', group: 'A', enabled: true, days_of_week: 127, on_local: '08:00', off_local: '17:00' };

async function fakeController(page: Page, status = 'available', unread = 0) {
  const state = { programs: [{ ...pump }] as Program[], app: [] as unknown[], revision: 1, requests: [] as { method: string; path: string; body: any }[], reading: false, group: 'A', filtration: undefined as object | undefined };

  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons: [{ id: 'pump', label: 'Filter Pump', device_type: 'Pump', pump_type: 'FilterCirculation' }, { id: 'heat', label: 'Pool Heat', device_type: 'Heater', body_of_water: 'Pool' }, { id: 'solar', label: 'Solar Heat', device_type: 'Heater', body_of_water: 'Shared' }, { id: 'light', label: 'Pool Light' }] } }));
  await page.route('**/api/schedules', (route) => route.fulfill({ json: state.app }));
  await page.route('**/api/controller/schedules**', async (route) => {
    const req = route.request();
    const path = new URL(req.url()).pathname;
    if (req.method() === 'GET') {
      await route.fulfill({ json: { status, active_group: state.group, reading: state.reading, auto_switch: false, unread_programs: unread, revision: state.revision, schedules: state.programs, filtration: state.filtration } });
      return;
    }
    const body = req.postDataJSON();
    state.requests.push({ method: req.method(), path, body });
    state.revision += 1;
    if (path.endsWith('/adopt')) { state.programs = []; state.app = [{ uuid: 'a1', name: 'Filter Pump', enabled: true, days_of_week: 127, time_local: '08:00', action: { type: 'button_on', target: 'Filter Pump' } }]; }
    else if (req.method() === 'POST' && !path.endsWith('/refresh')) { state.programs.push({ ...pump, ...body, name: body.target, id: `iaq-A-${state.programs.length + 1}` }); }
    else if (req.method() === 'PUT') { state.programs[0] = { ...state.programs[0], ...body }; }
    else if (req.method() === 'DELETE') { state.programs = []; }
    await route.fulfill({ json: { status: 'queued' } });
  });

  await page.goto('/');
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  return state;
}

test('a controller program can be created with the day choices the controller accepts', async ({ page }) => {
  const state = await fakeController(page);
  await page.getByRole('button', { name: 'New controller program' }).click();

  const form = page.getByTestId('program-form');
  const days = form.getByRole('group', { name: 'Days' });
  await expect(days.getByRole('button', { name: 'Every day' })).toHaveAttribute('aria-pressed', 'true');
  await expect(days.locator('button:visible')).toHaveCount(4);
  await days.getByRole('button', { name: 'One day' }).click();
  await days.getByRole('button', { name: 'Fri' }).click();
  await expect(days.locator('button:visible')).toHaveCount(11);
  await expect(days.getByRole('button', { name: 'Fri' })).toHaveAttribute('aria-pressed', 'true');
  await form.getByLabel('Target device').selectOption('Pool Light');
  await form.getByLabel('On time').fill('19:00');
  await form.getByLabel('Off time').fill('22:30');
  await form.getByRole('button', { name: 'Weekends' }).click();
  await form.getByRole('button', { name: 'Send to controller' }).click();

  await expect(page.locator('.sched-row', { hasText: 'Pool Light' })).toBeVisible(CONFIRM);
  await expect(page.getByText('The controller confirmed the change.')).toBeVisible(CONFIRM);
  expect(state.requests).toEqual([{ method: 'POST', path: '/api/controller/schedules', body: { target: 'Pool Light', on_local: '19:00', off_local: '22:30', days_of_week: 96 } }]);
});

test('editing keeps the device fixed and sends only a real change', async ({ page }) => {
  const state = await fakeController(page);
  const row = page.locator('.sched-row', { hasText: 'Filter Pump' });
  const form = page.getByTestId('program-form');

  await row.getByRole('button', { name: 'Edit' }).click();
  await expect(form.getByLabel('Target device')).toBeDisabled();
  await expect(form.getByLabel('Target device')).toHaveValue('Filter Pump');
  await expect(form.getByRole('button', { name: 'Every day' })).toHaveAttribute('aria-pressed', 'true');
  await form.getByRole('button', { name: 'Send to controller' }).click();
  await expect(form).toBeHidden();
  expect(state.requests).toEqual([]);

  await row.getByRole('button', { name: 'Edit' }).click();
  await form.getByLabel('Off time').fill('08:00');
  await form.getByRole('button', { name: 'Send to controller' }).click();
  await expect(page.getByText(/on time and an off time that are different/)).toBeVisible();
  await form.getByLabel('Off time').fill('18:00');
  await form.getByRole('button', { name: 'Send to controller' }).click();
  await expect(page.getByText('The controller confirmed the change.')).toBeVisible(CONFIRM);
  expect(state.requests).toEqual([{ method: 'PUT', path: '/api/controller/schedules/iaq-A-1', body: { target: 'Filter Pump', on_local: '08:00', off_local: '18:00', days_of_week: 127 } }]);
});

test('a filter pump program can be a filtration run', async ({ page }) => {
  const state = await fakeController(page);
  const row = page.locator('.sched-row', { hasText: 'Filter Pump' });
  const form = page.getByTestId('program-form');
  const choice = form.getByLabel('Sanitisation filtration run');

  // The server offers it only if it can follow the pump.
  await row.getByRole('button', { name: 'Edit' }).click();
  await expect(choice).toBeHidden();
  await form.getByRole('button', { name: 'Cancel' }).click();

  state.filtration = { pumps: ['Filter Pump'], program_id: 'iaq-A-1', status: 'restarting', restarts: 0 };
  await page.reload();
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await row.getByRole('button', { name: 'Edit' }).click();
  await choice.check();
  await form.getByRole('button', { name: 'Send to controller' }).click();
  await expect(form).toBeHidden();
  await expect(row.getByText('Filtration run', { exact: true })).toBeVisible();
  await expect(row.getByText('The panel stopped the pump.')).toBeVisible();
  expect(state.requests).toEqual([{ method: 'PUT', path: '/api/controller/schedules/iaq-A-1', body: { target: 'Filter Pump', on_local: '08:00', off_local: '17:00', days_of_week: 127, filtration_run: true } }]);

  await page.getByRole('button', { name: 'New controller program' }).click();
  await form.getByLabel('Target device').selectOption('Pool Light');
  await expect(choice).toBeHidden();
});

test('a pump program that overlaps a pool heater program has a note', async ({ page }) => {
  const state = await fakeController(page);
  const row = page.locator('.sched-row', { hasText: 'Filter Pump' });
  const note = row.getByText(/The panel can stop the pump before the off time/);
  const show = async (heater: Partial<Program>, own: Partial<Program> = {}) => {
    state.programs = [{ ...pump, ...own }, { ...pump, id: 'iaq-A-2', name: 'Pool Heat', target: 'Pool Heat', ...heater }];
    await page.reload();
    await page.locator('.nav-link', { hasText: 'Schedules' }).click();
    await expect(page.locator('.sched-row')).toHaveCount(2);
  };

  await show({ on_local: '09:00', off_local: '13:30' });
  await expect(note).toHaveText(/\(Pool Heat\)\.$/);
  await expect(row.locator('.sched-conflict-flag')).toBeHidden();

  // The advice to select a filtration run is there only if the server offers it.
  state.filtration = { pumps: ['Filter Pump'], program_id: '', status: 'idle', restarts: 0 };
  await show({ on_local: '09:00', off_local: '13:30' });
  await expect(note).toHaveText(/select “Sanitisation filtration run”\.$/);
  await show({ on_local: '09:00', off_local: '13:30' }, { filtration_run: true });
  await expect(note).toBeHidden();

  // It starts when the pump stops, it operates on different days, or it is solar heat.
  await show({ on_local: '17:00', off_local: '18:00' });
  await expect(note).toBeHidden();
  await show({ days_of_week: 0x60 }, { days_of_week: 0x1f });
  await expect(note).toBeHidden();
  await show({ name: 'Solar Heat', target: 'Solar Heat' });
  await expect(note).toBeHidden();

  // Sunday night continues on Monday.
  await show({ on_local: '22:00', off_local: '09:00', days_of_week: 0x40 }, { days_of_week: 0x01 });
  await expect(note).toBeVisible();
});

test('delete and move to app ask first', async ({ page }) => {
  const state = await fakeController(page);
  const row = page.locator('.sched-row', { hasText: 'Filter Pump' });

  page.once('dialog', (dialog) => dialog.dismiss());
  await row.getByRole('button', { name: 'Delete' }).click();
  expect(state.requests).toEqual([]);

  page.once('dialog', (dialog) => dialog.accept());
  await row.getByRole('button', { name: 'Move to app' }).click();
  await expect(row.locator('.tag-app')).toBeVisible(CONFIRM);
  await expect(row.locator('.tag-controller')).toHaveCount(0);
  expect(state.requests.map((r) => `${r.method} ${r.path}`)).toEqual(['POST /api/controller/schedules/iaq-A-1/adopt']);
});

test('programs can be read again, and the page says when no panel can', async ({ page }) => {
  const state = await fakeController(page);
  await page.getByRole('button', { name: 'Read programs' }).click();
  await expect(page.getByRole('button', { name: 'Read programs' })).toBeDisabled();
  await expect(page.getByRole('button', { name: 'Read programs' })).toBeEnabled(CONFIRM);
  expect(state.requests.map((r) => r.path)).toEqual(['/api/controller/schedules/refresh']);
  await expect(page.getByText('Auto switch is off.')).toBeVisible();

  await page.unroute('**/api/controller/schedules**');
  await fakeController(page, 'unsupported');
  await expect(page.getByText('No connected panel can read the controller programs.')).toBeVisible();
  await expect(page.getByRole('button', { name: 'Read programs' })).toBeHidden();
  await expect(page.locator('.sched-row').getByRole('button', { name: 'Edit' })).toBeHidden();
});

test('the refresh route is not taken for a program id', async ({ request }) => {
  // This replay has no emulated panel, so the real refresh handler answers 503. The item route
  // would refuse POST with 405.
  const resp = await request.post('/api/controller/schedules/refresh');
  expect(resp.status()).not.toBe(405);
  expect(resp.status()).not.toBe(404);
});

test('the page tells how many programs the panel has that the app cannot read', async ({ page }) => {
  await fakeController(page, 'available', 2);
  await expect(page.getByText('The panel has more programs that the app cannot read (2).')).toBeVisible();
});

test('two quick presses start one read, and the page shows it until it ends', async ({ page }) => {
  const state = await fakeController(page);
  const button = page.getByRole('button', { name: 'Read programs' });
  await expect(page.locator('.sched-row')).toBeVisible();   // the first load has ended
  state.reading = true;
  await button.evaluate((element: HTMLButtonElement) => { element.click(); element.click(); });

  await expect(page.getByTestId('programs-reading')).toBeVisible();
  await expect(button).toBeDisabled();
  await page.waitForTimeout(4000);   // longer than one reload of the page's data
  await expect(page.getByTestId('programs-reading')).toBeVisible();

  state.reading = false;
  await expect(page.getByTestId('programs-reading')).toBeHidden(CONFIRM);
  await expect(page.getByText('The app has read the controller programs.')).toBeVisible();
  await expect(button).toBeEnabled();
  expect(state.requests.map((r) => r.path)).toEqual(['/api/controller/schedules/refresh']);
});

test('a read that something else started shows too, and a failed one is reported', async ({ page }) => {
  const state = await fakeController(page);
  const button = page.getByRole('button', { name: 'Read programs' });
  await expect(page.locator('.sched-row')).toBeVisible();
  state.reading = true;
  await page.reload();
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await expect(page.getByTestId('programs-reading')).toBeVisible();
  await expect(button).toBeDisabled();
  state.reading = false;
  await expect(button).toBeEnabled(CONFIRM);
  await expect(page.getByTestId('programs-reading')).toBeHidden();

  await button.click();
  state.revision = 1;   // the panel read nothing new
  await expect(page.getByText('The app could not read the controller programs. Try again.')).toBeVisible(CONFIRM);
});

test('the active group shows above the schedules, also when it has no programs', async ({ page }) => {
  const state = await fakeController(page);
  const note = page.getByText('This view shows the active program group (A)');
  await expect(note).toBeVisible();
  expect((await note.boundingBox())!.y).toBeLessThan((await page.locator('.sched-row').first().boundingBox())!.y);

  state.programs = [];
  state.group = 'B';
  await page.reload();
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await expect(page.getByText('This view shows the active program group (B)')).toBeVisible();
});

test('the timeline shows an overnight program on both days, inside the day', async ({ page }) => {
  const state = await fakeController(page);
  // Thursday 14:00 to Friday 11:00.
  state.programs = [{ ...pump, name: 'Solar Heat', target: 'Solar Heat', days_of_week: 1 << 3, on_local: '14:00', off_local: '11:00' }];
  await page.reload();
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await page.getByRole('button', { name: 'Timeline' }).click();

  const bars = page.locator('.sched-bar');
  const position = () => bars.evaluateAll((all) => all.map((bar) => [(bar as HTMLElement).style.left, (bar as HTMLElement).style.width]));

  await page.locator('.sched-timeline-card .sched-day-chip').nth(3).click();
  await expect.poll(position).toEqual([['58.33%', '41.67%']]);
  await page.locator('.sched-timeline-card .sched-day-chip').nth(4).click();
  await expect.poll(position).toEqual([['0%', '45.83%']]);
  await page.locator('.sched-timeline-card .sched-day-chip').nth(5).click();
  await expect(bars).toHaveCount(0);


  // Every day: the end of yesterday's run and the start of today's run.
  state.programs[0].days_of_week = 127;
  await page.reload();
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();
  await page.getByRole('button', { name: 'Timeline' }).click();
  await expect.poll(position).toEqual([['0%', '45.83%'], ['58.33%', '41.67%']]);
  await expect(bars).toHaveText(['→ 11:00', '14:00 →']);
});

test('the list and the timeline show the days of a program', async ({ page }) => {
  const state = await fakeController(page);
  state.programs = [
    { ...pump, id: '1', days_of_week: 31 },
    { ...pump, id: '2', name: 'Pool Light', target: 'Pool Light', days_of_week: 1 << 4, on_local: '20:00', off_local: '01:00' },
  ];
  await page.reload();
  await page.locator('.nav-link', { hasText: 'Schedules' }).click();

  const row = page.locator('.sched-row', { hasText: 'Pool Light' });
  await expect(row).toContainText('Fridays · 20:00–01:00 (next day)');
  await expect(row.locator('.sched-week i')).toHaveText(['M', 'T', 'W', 'T', 'F', 'S', 'S']);
  await expect(row.locator('.sched-week i.on')).toHaveCount(1);
  await expect(page.locator('.sched-row', { hasText: 'Filter Pump' })).toContainText('Weekdays · 08:00–17:00');

  await page.getByRole('button', { name: 'Timeline' }).click();
  await page.locator('.sched-timeline-card .sched-day-chip').nth(4).click();
  const label = page.locator('.sched-trk-label', { hasText: 'Filter Pump' });
  await expect(label).toContainText('Weekdays');
  await expect(label.locator('.sched-week i.on')).toHaveCount(5);

  // On a phone the times do not fit in the bar, so they are above it. The bar fills its row.
  await page.setViewportSize({ width: 390, height: 844 });
  await expect(label).toContainText('08:00–17:00');
  await expect(label.locator('.sched-trk-times')).toBeVisible();
  const heights = await page.locator('.sched-bar').first().evaluate((bar) => [bar.clientHeight, bar.parentElement!.clientHeight]);
  expect(heights[0]).toBe(heights[1]);
});
