import { test, expect } from '@playwright/test';

/**
 * E2E — live equipment readings in the Detailed view.
 *
 * The replay fixture has no variable-speed pump, so the button list is stubbed and the
 * WebSocket frames are handed to the pool store directly.
 */

// Playwright cannot route requests that go through the service worker.
test.use({ serviceWorkers: 'block' });

const PUMP_ID = '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b90';

test('variable-speed pump readings follow PumpUpdate events', async ({ page }) => {
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons: [
    { id: PUMP_ID, label: 'Main Pump', display_label: 'Main Pump', device_type: 'Pump', status: 'Running', controllable: true,
      rpm: 2750, power_watts: 1456, flow_gpm: 60, readings_last_updated: 1782600000 },
    { id: '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b91', label: 'Old Pump', display_label: 'Old Pump', device_type: 'Pump', status: 'Off', controllable: true },
  ] } }));

  await page.goto('/#detailed');
  const readings = page.getByTestId('pump-readings');
  await expect(readings).toHaveCount(1);
  await expect(readings).toContainText('2,750 rpm');
  await expect(readings).toContainText('1,456 W');
  await expect(readings).toContainText('60 gpm');

  const send = (payload: object) => page.evaluate((p) => {
    (window as any).Alpine.store('pool').handleEvent({ type: 'PumpUpdate', payload: p });
  }, { device_id: PUMP_ID, label: 'Main Pump', ...payload });

  await send({ rpm: 0, power_watts: 0, flow_gpm: 0, readings_last_updated: 1782600060 });
  await expect(readings).toContainText('0 rpm');

  // The pump stopped reporting.
  await send({ rpm: null, power_watts: null, flow_gpm: null, readings_last_updated: null });
  await expect(readings.locator('.kv-v')).toHaveText(['--', '--', '--']);
});

test('heater faults follow HeaterUpdate events', async ({ page }) => {
  const heaterId = '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b92';
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons: [
    { id: heaterId, label: 'Pool Heat', display_label: 'Pool Heat', device_type: 'Heater', status: 'Enabled', controllable: true,
      heater_running: true, heater_faults: [] },
    { id: '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b93', label: 'Solar Heat', display_label: 'Solar Heat', device_type: 'Heater', status: 'Off', controllable: true },
  ] } }));

  await page.goto('/#detailed');
  const values = page.getByTestId('heater-report').locator('.kv-v');
  await expect(values).toHaveText(['On', 'None']);

  const send = (payload: object) => page.evaluate((p) => {
    (window as any).Alpine.store('pool').handleEvent({ type: 'HeaterUpdate', payload: p });
  }, { device_id: heaterId, label: 'Pool Heat', ...payload });

  await send({ heater_running: false, heater_faults: ['HighLimit', 'WaterTooHot'] });
  await expect(values).toHaveText(['Off', 'High limit, Water too hot']);

  await send({ heater_running: true, heater_cooling: true, heater_faults: [] });
  await expect(values).toHaveText(['Cooling', 'None']);

  await send({ heater_running: null, heater_cooling: null, heater_faults: null });
  await expect(values).toHaveText(['--', '--']);
});

test('ChemLink settings follow ChemistryUpdate events', async ({ page }) => {
  const orp = { setpoint_mv: 750, high_alert_mv: 800, low_alert_mv: 600, feeder: 'Liquid', feed_seconds: 15,
    delay_minutes: 45, wait_for_ph: false, stop_ph: true, next_cleaning: '12-22' };
  await page.route('**/api/equipment', async (route) => {
    const response = await route.fetch();
    const equipment = await response.json();
    equipment.chemistry.controller = { orp, ph: null };
    await route.fulfill({ response, json: equipment });
  });

  await page.goto('/#detailed');
  const values = page.getByTestId('chemistry-controller').locator('.kv-v');
  await expect(values).toHaveText(['750 mV', '600 – 800 mV', 'Liquid', 'Dec 22']);

  const send = (controller: object | null) => page.evaluate((c) => {
    (window as any).Alpine.store('pool').handleEvent({ type: 'ChemistryUpdate', payload: { controller: c } });
  }, controller);

  await send({ orp, ph: { setpoint: 7.4, high_alert: 7.8, low_alert: 7, feeder: 'Granular', chemical: 'Acid', feed_seconds: 15,
    delay_minutes: 45, next_cleaning: null, next_calibration: '01-05' } });
  await expect(values).toHaveText(['750 mV', '600 – 800 mV', 'Liquid', 'Dec 22',
    '7.4', '7.0 – 7.8', 'Granular, Acid', '--', 'Jan 5']);
  await expect(values.locator('.kv-note')).toHaveCount(0);

  // From before a restart of the app.
  await send({ orp: { ...orp, cached: true }, ph: null });
  await expect(values.locator('.kv-note')).toHaveText(Array(4).fill('last known'));

  await send(null);
  await expect(values).toHaveCount(0);
});

test('laminar pattern follows LightUpdate events', async ({ page }) => {
  const lightId = '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b94';
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons: [
    { id: lightId, label: 'Laminar Pulse', display_label: 'Laminar Pulse', device_type: 'Light', status: 'On', controllable: false,
      light_pattern: 'TimedSlow' },
  ] } }));

  await page.goto('/#dashboard');
  const state = page.locator('.other-equip-row').filter({ hasText: 'Laminar Pulse' }).locator('.other-equip-status');
  await expect(state).toHaveText('Every 8 seconds');

  const send = (type: string, payload: object) => page.evaluate((event) => {
    (window as any).Alpine.store('pool').handleEvent(event);
  }, { type, payload });

  await send('LightUpdate', { device_id: lightId, label: 'Laminar Pulse', light_pattern: 'RandomSingle' });
  await expect(state).toHaveText('Random, single');

  await send('LightUpdate', { device_id: lightId, label: 'Laminar Pulse', light_pattern: null });
  await send('ButtonStateChange', { button_id: lightId, status: 'Unknown' });
  await expect(state).toHaveText('Unknown');
});

test('dimmer level follows LightUpdate events', async ({ page }) => {
  const dimmerId = '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b95';
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons: [
    { id: dimmerId, label: 'Patio', display_label: 'Patio', device_type: 'Auxillary', status: 'On', controllable: true,
      light_type: 'Dimmer', brightness_percent: 75 },
    { id: '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b96', label: 'Jets', display_label: 'Jets', device_type: 'Auxillary', status: 'On', controllable: true },
  ] } }));

  await page.goto('/#dashboard');
  const level = page.locator('.eq-control').filter({ hasText: 'Patio' }).locator('.eq-control-status');
  await expect(level).toHaveText('On · 75%');
  await expect(page.locator('.eq-control').filter({ hasText: 'Jets' }).locator('.eq-control-status')).toBeHidden();

  const send = (type: string, payload: object) => page.evaluate((event) => {
    (window as any).Alpine.store('pool').handleEvent(event);
  }, { type, payload });

  await send('LightUpdate', { device_id: dimmerId, label: 'Patio', light_type: 'Dimmer', brightness_percent: 25 });
  await expect(level).toHaveText('On · 25%');

  await send('LightUpdate', { device_id: dimmerId, label: 'Patio', light_type: 'Dimmer', brightness_percent: 0 });
  await send('ButtonStateChange', { button_id: dimmerId, status: 'Off' });
  await expect(level).toBeHidden();
});

test('freeze protection and OneTouch buttons follow SystemStateUpdate events', async ({ page }) => {
  await page.goto('/#detailed');
  const freeze = page.getByTestId('freeze-protection');
  const buttons = page.getByTestId('onetouch-buttons');

  const send = (payload: object) => page.evaluate((p) => {
    (window as any).Alpine.store('system').handleEvent({ type: 'SystemStateUpdate', payload: p });
  }, { state: 'ready', ...payload });

  // A panel that does not send them has no rows.
  await send({ freeze_protection_active: null, onetouch_buttons: [] });
  await expect(freeze).toBeHidden();
  await expect(buttons).toBeHidden();

  await send({ freeze_protection_active: true, onetouch_buttons: [
    { id: 1, label: 'All OFF', is_on: false }, { id: 2, label: 'Spa Mode', is_on: true }] });
  await expect(freeze.locator('.kv-v')).toHaveText('On');
  await expect(buttons.locator('.kv-v')).toHaveText('Spa Mode');
});

test('the level of a dimmer and the colour of a light can be set', async ({ page }) => {
  const dimmerId = '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b95';
  const colourId = '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b97';
  const laminarId = '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b99';
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons: [
    { id: dimmerId, label: 'Patio', display_label: 'Patio', device_type: 'Auxillary', status: 'On', controllable: true,
      light_type: 'Dimmer', brightness_percent: 75, light_settable: true },
    { id: colourId, label: 'Pool Light', display_label: 'Pool Light', device_type: 'Auxillary', status: 'Off', controllable: true,
      light_type: 'ColourLight', light_model: 'SamSal', light_pattern: null, light_patterns: ['White', 'Blue'], light_settable: true },
    { id: '4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b98', label: 'Garden', display_label: 'Garden', device_type: 'Auxillary', status: 'On', controllable: true,
      light_type: 'Dimmer', brightness_percent: 50, light_settable: false },
    { id: laminarId, label: 'Laminar Pulse', display_label: 'Laminar Pulse', device_type: 'Light', status: 'On', controllable: false,
      light_type: 'Laminar', light_pattern: 'TimedSlow', light_patterns: ['NoPulse', 'TimedSlow', 'PatternFast'], light_settable: true },
  ] } }));
  const sent: [string, object][] = [];
  await page.route('**/api/equipment/lights/*', (route) => {
    sent.push([route.request().url().split('/').pop()!, route.request().postDataJSON()]);
    return route.fulfill({ json: { status: 'success', command_id: `command-${sent.length}` } });
  });

  await page.goto('/#dashboard');
  const lights = page.getByTestId('light-controls');
  await expect(lights.locator('.light-row')).toHaveCount(3);

  const set = lights.getByRole('button', { name: 'Set' });
  await expect(set).toBeDisabled();
  await lights.getByLabel('Level of Patio').fill('30');
  await set.click();
  await expect.poll(() => sent).toEqual([[dimmerId, { brightness_percent: 30 }]]);

  // The panel does not report a colour, so the list goes back to its first line.
  const colours = lights.getByLabel('Colour of Pool Light');
  await colours.selectOption('Blue');
  await expect.poll(() => sent[1]).toEqual([colourId, { light_pattern: 'Blue' }]);
  await expect(colours).toHaveValue('');

  await lights.getByLabel('Pattern of Laminar Pulse').selectOption({ index: 3 });
  await expect.poll(() => sent[2]).toEqual([laminarId, { light_pattern: 'PatternFast' }]);
});

test('a ChemLink change sends only the new values and waits for the panel', async ({ page }) => {
  const commandId = 'chem-1';
  const sent: object[] = [];
  let state = 'Queued';
  await page.route('**/api/equipment/chemistry/controller', async (route) => {
    if (route.request().method() === 'POST') {
      sent.push(route.request().postDataJSON());
      return route.fulfill({ json: { status: 'success', command_id: commandId } });
    }
    return route.fulfill({ json: { can_edit: true, settings: null, possible: {
      orp: { setpoint_mv: [690, 700, 710], high_alert_mv: [800], low_alert_mv: [600], feed_seconds: [0.5, 60], delay_minutes: [45], wait_for_ph: [false, true], stop_ph: [false, true] },
      ph: { setpoint: [7.4, 7.5], high_alert: [8], low_alert: [6], feed_seconds: [15], delay_minutes: [45] },
    } } });
  });
  await page.route(`**/api/equipment/commands/${commandId}`, (route) => route.fulfill({ json: { command_id: commandId, state } }));

  let hasChemlink = false;
  await page.route('**/api/equipment', async (route) => {
    const response = await route.fetch();
    const equipment = await response.json();
    equipment.chemistry.controller = hasChemlink ? {
      orp: { setpoint_mv: 750, high_alert_mv: 800, low_alert_mv: 600, feeder: 'Liquid', feed_seconds: 60, feed_continuous: false,
        delay_minutes: 45, wait_for_ph: true, stop_ph: true, next_cleaning: '12-22', cached: false },
      ph: null,
    } : null;
    await route.fulfill({ response, json: equipment });
  });

  await page.goto('/#detailed');
  const card = page.getByTestId('chemistry-settings');
  await expect(card).toBeHidden();

  hasChemlink = true;
  await page.reload();
  await card.getByRole('button', { name: 'Change settings' }).click();
  await expect(card.locator('select')).toHaveCount(7);   // no pH settings, so no fields for them

  // A present value that is not in the menu of the panel is shown also.
  const target = card.getByLabel('ORP target');
  await expect(target.locator('option:checked')).toHaveText('750 mV');
  const save = card.getByRole('button', { name: 'Save' });
  await expect(save).toBeDisabled();

  await target.selectOption({ label: '700 mV' });
  await card.getByLabel('ORP feed time').selectOption({ label: 'Continuous' });
  await card.getByLabel('Wait for pH').selectOption({ label: 'No' });
  await card.getByLabel('Stop pH').selectOption({ label: 'No' });
  await card.getByLabel('Stop pH').selectOption({ label: 'Yes' });   // back to the present value
  await save.click();
  await expect.poll(() => sent).toEqual([{ orp: { setpoint_mv: 700, feed_continuous: true, wait_for_ph: false } }]);

  await expect(card.getByRole('status')).toHaveText('The app changes the settings.');
  await expect(target).toBeDisabled();
  state = 'Applied';
  await expect(card.getByRole('status')).toHaveText('The panel reports the new settings.', { timeout: 15_000 });
});

test('the freeze protection set point and Pool Setpoint 2 show only when the panel reports them', async ({ page }) => {
  let reported = false;
  await page.route('**/api/equipment', async (route) => {
    const body = await (await route.fetch()).json();
    const value = (celsius: number) => (reported ? { celsius, fahrenheit: celsius * 1.8 + 32 } : null);
    body.temperatures = { ...body.temperatures, freeze_protect: value(3), pool_setpoint_2: value(15) };
    await route.fulfill({ json: body });
  });
  const freeze = page.getByTestId('freeze-setpoint');
  const pool2 = page.getByTestId('pool-setpoint-2');

  await page.goto('/#detailed');
  await expect(page.getByText('System status', { exact: true })).toBeVisible();
  await expect(freeze).toBeHidden();
  await expect(pool2).toBeHidden();

  reported = true;
  await page.reload();
  await expect(freeze.locator('.kv-v')).toContainText('3');
  await expect(pool2.locator('.kv-v')).toContainText('15');
});

test('a set point of the panel menus is changed with a value that the panel accepts', async ({ page }) => {
  const commandId = 'freeze-1';
  const sent: object[] = [];
  let state = 'Queued';
  let freeze = 38;
  let canChange = false;
  const celsius = (fahrenheit: number) => (fahrenheit - 32) * 5 / 9;
  await page.route('**/api/equipment/setpoints', async (route) => {
    if (route.request().method() === 'POST') {
      sent.push(route.request().postDataJSON());
      return route.fulfill({ json: { freeze_protect: { status: 'success', command_id: commandId } } });
    }
    return route.fulfill({ json: { possible: { freeze_protect: canChange ? [34, 35, 36, 37, 38, 39, 40, 41, 42].map(celsius) : null, pool_2: null } } });
  });
  await page.route(`**/api/equipment/commands/${commandId}`, (route) => route.fulfill({ json: { command_id: commandId, state } }));
  await page.route('**/api/equipment', async (route) => {
    const response = await route.fetch();
    const equipment = await response.json();
    equipment.temperatures.freeze_protect = { celsius: celsius(freeze), fahrenheit: freeze };
    await route.fulfill({ response, json: equipment });
  });

  await page.goto('/#detailed');
  const card = page.getByTestId('panel-set-points');
  await expect(page.getByTestId('freeze-setpoint')).toBeVisible();
  await expect(card).toBeHidden();

  canChange = true;
  await page.reload();
  await card.getByRole('button', { name: 'Change set points' }).click();
  const select = card.getByLabel('Freeze protection set point');
  await expect(card.locator('select')).toHaveCount(1);
  await expect(select.locator('option')).toHaveCount(10);   // nine values, and the hidden one for "not known"
  const save = card.getByRole('button', { name: 'Save' });
  await expect(save).toBeDisabled();
  const present = await select.inputValue();
  expect(present).toBe('4');

  await select.selectOption('5');
  await save.click();
  await expect.poll(() => sent.length).toBe(1);
  expect((sent[0] as { freeze_protect: number }).freeze_protect).toBeCloseTo(celsius(39), 5);

  await expect(card.getByRole('status')).toHaveText('The app changes the settings.');
  await expect(select).toBeDisabled();
  freeze = 39;
  state = 'Applied';
  await expect(card.getByRole('status')).toHaveText('The panel reports the new settings.', { timeout: 15_000 });
  await expect(select).toHaveValue('5');
  await expect(save).toBeDisabled();
});
