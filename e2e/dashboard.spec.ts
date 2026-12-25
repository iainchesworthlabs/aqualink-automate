import { test, expect } from '@playwright/test';

/**
 * Dashboard UX redesign:
 *   - chemistry consolidated into one section (no duplicate chlorinator card),
 *   - equipment controls limited to controllable devices, rendered as switches,
 *   - a `controllable` flag on the buttons API drives the split.
 */

function isHeater(b: any): boolean {
  return b.device_type === 'Heater' || (b.label && String(b.label).toLowerCase().includes('heat'));
}

test('buttons API exposes a controllable flag; chlorinator/unknown are not controllable', async ({ request }) => {
  const buttons = (await (await request.get('/api/equipment/buttons')).json()).buttons;
  test.skip(!Array.isArray(buttons) || buttons.length === 0, 'no devices discovered in this fixture');

  for (const b of buttons) {
    expect(typeof b.controllable).toBe('boolean');
  }
  for (const b of buttons.filter((x: any) => x.device_type === 'Chlorinator' || x.device_type === 'Unknown')) {
    expect(b.controllable).toBe(false);
  }
});

test('dashboard has one consolidated chemistry section — no duplicate chlorinator card', async ({ page }) => {
  await page.goto('/');
  // The dashboard section title and the Detailed view's card header both read
  // "Water Chemistry" (both always in the DOM via x-show), so target the
  // dashboard section title specifically.
  await expect(page.locator('.section-title', { hasText: 'Water Chemistry' })).toBeVisible();
  await expect(page.getByText('Chemistry / Chlorinator')).toHaveCount(0);
});

test('chlorinator output control: API validates, and the slider renders when present', async ({ page, request }) => {
  // A valid percentage is handled (200 toggled, or 503 when no commandable
  // chlorinator/iAQ device is present in this minimal fixture).
  const ok = await request.post('/api/equipment/chlorinator', { data: { percentage: 60 } });
  expect([200, 503]).toContain(ok.status());

  // Out-of-range is rejected BEFORE dispatch.
  expect((await request.post('/api/equipment/chlorinator', { data: { percentage: 150 } })).status()).toBe(400);
  expect((await request.post('/api/equipment/chlorinator', { data: { boost: 'yes' } })).status()).toBe(400);

  // Boost is accepted/handled.
  expect([200, 503]).toContain((await request.post('/api/equipment/chlorinator', { data: { boost: true } })).status());

  // The target control is integrated into the SWG Output tile (the fixture
  // materialises a chlorinator). The tile is x-show="present"/x-cloak until the
  // replayed AquaRite feed flips chlorinatorPresent, so allow it time to appear.
  await page.goto('/');
  // Scope to the SWG tile: the Detailed view also has a "SWG output" kv row.
  await expect(page.locator('.swg-card').getByText('SWG Output')).toBeVisible({ timeout: 15_000 });
  await expect(page.locator('.swg-card .swg-slider')).toBeVisible({ timeout: 15_000 });
  await expect(page.locator('.swg-card').getByRole('button', { name: 'Boost' })).toBeVisible({ timeout: 15_000 });

  // A 0% reading must explain itself. generating_percent is the INSTANTANEOUS output and
  // reads 0 whenever the cell is idle, which alone cannot say whether the chlorinator is
  // switched off or simply waiting for the filter pump; the card captions it with the
  // server-derived reason. The caption is deliberately hidden while the cell IS generating,
  // so key the assertion off what the API reports rather than the fixture's mood.
  const swg = (await (await request.get('/api/equipment')).json()).chemistry?.chlorinator;
  if (swg) {
    expect(swg).toHaveProperty('generating_reason');
    const reasonCaption = page.locator('.swg-card .swg-reason');
    if (swg.generating_reason === 'Generating') {
      await expect(reasonCaption).toBeHidden();
    } else {
      await expect(reasonCaption).toBeVisible({ timeout: 15_000 });
      await expect(reasonCaption).not.toBeEmpty();
    }
  }
});

const COMMAND_ID = '7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11';

// Deliver the event that the server sends when an accepted command reaches a final state.
const finishCommand = (page: any, state: string) =>
  page.evaluate(([command_id, state]: string[]) => {
    // @ts-expect-error Alpine is a global injected by alpine.min.js
    window.Alpine.store('pool').handleEvent({ type: 'CommandOutcome', payload: { command_id, state } });
  }, [COMMAND_ID, state]);

test('chlorinator target sliders stay adjustable while a set is being applied', async ({ page }) => {
  // The command endpoint answers as soon as a set is QUEUED; the panel then walks its menus for
  // 10-20 s before the value is on the wire. That window is what is under test, so stub a
  // successful queue rather than depend on the replay fixture having a commandable controller.
  await page.route('**/api/equipment/chlorinator', (route) =>
    route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify({ percentage: { status: 'success', value: 25, body: 'Pool', command_id: COMMAND_ID } }),
    }),
  );

  await page.goto('/');
  const card = page.locator('.swg-card');
  const slider = card.locator('.swg-slider').first();
  await expect(slider).toBeVisible({ timeout: 15_000 });

  // Move the pool target to a value it is not at (both are multiples of the slider's step),
  // then submit it.
  const current = Number(await slider.inputValue());
  const first = current === 25 ? 30 : 25;
  await slider.fill(String(first));
  const setBtn = card.locator('.swg-set-btn').first();
  await expect(setBtn).toBeEnabled();
  await setBtn.click();

  // The submit controls are held while the panel applies it (a second Set mid-walk is a
  // guaranteed 409)...
  await expect(card.locator('.cmd-pending')).toBeVisible();
  await expect(setBtn).toBeDisabled();
  await expect(card.getByRole('button', { name: 'Boost' })).toBeDisabled();

  // ...but the SLIDERS are not: dragging one sends nothing, and freezing it for the whole
  // walk is what made the target look unchangeable.
  await expect(slider).toBeEnabled();
  await slider.fill(String(first + 5));
  await expect(slider).toHaveValue(String(first + 5));

  // Only the reported outcome ends the "Applying" state and releases the submit controls.
  await finishCommand(page, 'Applied');
  await expect(card.locator('.cmd-pending')).toBeHidden();
  await expect(card.locator('.cmd-applied')).toBeVisible();
  await expect(setBtn).toBeEnabled();
});

for (const [state, badge] of [['Applied', '.cmd-applied'], ['Unconfirmed', '.cmd-timedout'], ['Failed', '.cmd-rejected']]) {
  test(`a setpoint change shows the outcome ${state} that the server reports`, async ({ page }) => {
    await page.route('**/api/equipment/setpoints', (route) =>
      route.fulfill({
        status: 200,
        contentType: 'application/json',
        body: JSON.stringify({ pool: { status: 'success', celsius: 28, command_id: COMMAND_ID } }),
      }),
    );

    await page.goto('/');
    await expect
      // @ts-expect-error Alpine is a global injected by alpine.min.js
      .poll(() => page.evaluate(() => window.Alpine?.store('system')?.commandsEnabled))
      .toBe(true);

    // The replay fixture reports no setpoint, so give the store one.
    await page.evaluate(() => {
      // @ts-expect-error Alpine is a global injected by alpine.min.js
      window.Alpine.store('pool').poolSetpoint = { celsius: 27, fahrenheit: 80.6 };
    });
    const row = page.locator('.setpoint-row:visible').first();
    await row.locator('.setpoint-btn').last().click();

    // Accepted is not applied.
    await expect(row.locator('.cmd-pending')).toBeVisible();
    await expect(row.locator('.cmd-applied')).toBeHidden();

    await finishCommand(page, state);
    await expect(row.locator(badge)).toBeVisible();
    await expect(row.locator('.cmd-pending')).toBeHidden();
  });
}

test('equipment controls render as switches for controllable devices only', async ({ page, request }) => {
  const buttons = (await (await request.get('/api/equipment/buttons')).json()).buttons;
  const controllable = buttons.filter((b: any) => b.controllable && !isHeater(b));
  test.skip(controllable.length === 0, 'no controllable non-heater devices in this fixture');

  await page.goto('/');
  await expect(page.locator('.eq-control').first()).toBeVisible();
  await expect(page.locator('.eq-switch').first()).toBeVisible();
  // The legacy icon-tile control is gone.
  await expect(page.locator('.eq-button')).toHaveCount(0);
});

test('chlorinator targets restored from the cache are labelled "last known" until confirmed', async ({ page }) => {
  await page.goto('/');
  await expect(page.locator('.swg-card .swg-slider').first()).toBeVisible({ timeout: 15_000 });

  const note = page.locator('.swg-card .swg-cached-note');
  await expect(note).toBeHidden();   // live targets carry no note

  // Make every chlorinator payload (REST fetch AND pushed event) report cached targets, which is
  // what the server says for a value restored from its equipment cache and not yet re-read.
  await page.evaluate(async () => {
    const pool = (window as any).Alpine.store('pool');
    (window as any).__applyChlorinator = pool._applyChlorinator;
    pool._applyChlorinator = function (swg: any) {
      return (window as any).__applyChlorinator.call(this, swg == null ? swg : { ...swg, setpoints_cached: true });
    };
    await pool._fetchEquipment();
  });
  await expect(note).toBeVisible();
  await expect(note).toContainText('Last known targets');

  // Once the panel confirms them the note goes away again.
  await page.evaluate(async () => {
    const pool = (window as any).Alpine.store('pool');
    pool._applyChlorinator = (window as any).__applyChlorinator;
    await pool._fetchEquipment();
  });
  await expect(note).toBeHidden();
});

for (const viewport of [{ width: 1080, height: 1920 }, { width: 1920, height: 1080 }]) {
  test(`the chlorinator controls stay inside their card at ${viewport.width}x${viewport.height}`, async ({ page }) => {
    await page.setViewportSize(viewport);
    await page.goto('/');
    const card = page.locator('.swg-card');
    await expect(card.locator('.swg-slider').first()).toBeVisible({ timeout: 15_000 });

    const outside = await card.evaluate((element) => {
      const edges = element.getBoundingClientRect();
      return [...element.querySelectorAll('.swg-target > *')]
        .filter((child) => (child as HTMLElement).offsetParent !== null)
        .map((child) => ({ name: child.className, box: child.getBoundingClientRect() }))
        .filter(({ box }) => box.left < edges.left || box.right > edges.right)
        .map(({ name }) => name);
    });
    expect(outside).toEqual([]);
  });
}

test('a view is created when it first opens, and then stays', async ({ page }) => {
  // The setup of all the views at the start took several seconds on a wall panel.
  await page.goto('/');
  await expect(page.locator('.dash-view')).toBeVisible();
  await expect(page.locator('.trends-view')).toHaveCount(0);

  await page.goto('/#trends');
  await expect(page.locator('.trends-view')).toBeVisible();
  await page.goto('/#dashboard');
  await expect(page.locator('.trends-view')).toBeHidden();
  await expect(page.locator('.trends-view')).toHaveCount(1);
});

test('the style sheets use only colours that older browser engines support', async ({ request }) => {
  // Android wall panels can have a browser engine without oklch() and color-mix() (Chromium before 111).
  for (const sheet of ['app.css', 'components.css']) {
    const rules = (await (await request.get(`/styles/${sheet}`)).text()).replace(/\/\*[\s\S]*?\*\//g, '');
    expect(rules).not.toMatch(/oklch\(|color-mix\(/);
  }
});

test('the setpoint buttons change the target by one degree in both directions', async ({ page }) => {
  await page.goto('/');
  await expect
    .poll(() => page.evaluate(() => (window as any).Alpine?.store('system')?.commandsEnabled))
    .toBe(true);
  const sent: unknown[] = [];
  await page.route('**/api/equipment/setpoints', (route) => {
    sent.push(route.request().postDataJSON());
    return route.fulfill({ status: 503, json: { error: 'test' } });
  });
  // The replay fixture reports no setpoint, so give the store one.
  await page.evaluate(() => {
    (window as any).Alpine.store('pool').poolSetpoint = { celsius: 27, fahrenheit: 80.6 };
  });
  const buttons = page.locator('.setpoint-row:visible').first().locator('.setpoint-btn');
  await buttons.first().click();
  await expect.poll(() => sent).toEqual([{ pool: 26 }]);
  await buttons.last().click();
  await expect.poll(() => sent).toEqual([{ pool: 26 }, { pool: 28 }]);
});
