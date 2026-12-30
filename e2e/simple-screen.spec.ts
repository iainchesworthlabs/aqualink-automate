import { test, expect, type Page } from '@playwright/test';

/**
 * Quick Controls, for a person who only wants to use the pool or the spa.
 * The equipment is mocked, so that the tests can use different pools and switch them.
 */

// A service worker would send the requests past the mocks.
test.use({ serviceWorkers: 'block' });

type Body = 'Pool' | 'Spa';
interface Pool { bodies?: Body[]; salt?: number; ph?: number; orp?: number; spaTemp?: number | null; poolTemp?: null; separate?: boolean; fahrenheit?: boolean; whole?: boolean; spaTarget?: number; failHeater?: boolean; cooldown?: boolean; setup?: boolean; spaOn?: string[]; failWater?: boolean; }

const temperature = (celsius: number) =>
  ({ celsius, fahrenheit: celsius * 1.8 + 32, last_updated: Math.floor(Date.now() / 1000), stale: false });

async function openWith(page: Page, pool: Pool = {}): Promise<string[]> {
  const bodies = pool.bodies ?? ['Pool', 'Spa'];
  const commands: string[] = [];
  let spaOn = false;
  let coolingDown = false;
  let spaTarget = pool.spaTarget ?? 38;
  const buttons = [
    ...(pool.separate ? [['Pool Pump', 'Pump', 'Running'], ['Spa Heat', 'Heater', 'Off'], ['Spa Pump', 'Pump', 'Off']] : [['Filter Pump', 'Pump', 'Running'], ['Spa Heat', 'Heater', 'Off']]), ['Pool Light', 'Auxillary', 'On'],
    ['Spa Jets', 'Auxillary', 'On'], ['Cleaner', 'Auxillary', 'Off'], ['Aux5', 'Auxillary', 'Off'],
  ].map(([label, device_type, status], index) => ({ id: `b${index}`, label, device_type, status, controllable: true }))
    .filter((button) => bodies.includes('Spa') || !button.label.startsWith('Spa'));
  let notify: (type: string, payload: unknown) => void = () => {};

  await page.routeWebSocket(/\/ws\/equipment$/, (socket) => {
    notify = (type, payload) => socket.send(JSON.stringify({ type, payload }));
    notify('SystemStateUpdate', { state: 'ready', pool_configuration: pool.separate ? 'DualBody_DualEquipment' : 'DualBody_SharedEquipment', equipment_mode: 'Normal', alerts: [] });
  });
  let simple: object = { confirmed: !pool.setup, spaOn: Object.fromEntries((pool.spaOn ?? []).map((label) => [label, true])) };
  await page.route('**/api/preferences', (route) => {
    if (route.request().method() === 'PUT') simple = route.request().postDataJSON().ui.simple ?? simple;
    return route.fulfill({ json: { temperature_units: pool.fahrenheit ? 'Fahrenheit' : 'Celsius', ui: { simple } } });
  });
  await page.route('**/api/equipment', (route) => route.fulfill({ json: {
    temperatures: { pool: pool.poolTemp === null ? null : temperature(pool.whole ? 30 : 28), spa: pool.spaTemp === null ? null : temperature(pool.spaTemp ?? 30), air: temperature(pool.whole ? 25 : 24), spa_setpoint: temperature(spaTarget) },
    chemistry: { salt_ppm: pool.salt ?? 3600, ph: pool.ph ?? null, orp_mv: pool.orp ?? null, chlorinator: null },
    configuration: { pool_configuration: pool.separate ? 'DualBody_DualEquipment' : 'DualBody_SharedEquipment', heater_cooldown: coolingDown, panel_activity: coolingDown ? 'HeaterCooldown' : 'NoActivity', bodies: bodies.map((id) => ({ id, label: id, is_active: pool.separate ? id === 'Pool' || spaOn : (id === 'Spa') === spaOn })) },
  } }));
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({ json: { buttons } }));

  const accept = async (route: any, name: string, change: () => void) => {
    commands.push(name);
    const command_id = `c${commands.length}`;
    await route.fulfill({ json: { command_id } });
    change();
    notify('CommandOutcome', { command_id, state: 'Applied' });
  };
  const setStatus = (id: string, status: string) => {
    const button = buttons.find((each) => each.id === id)!;
    button.status = status;
    if (button.label === 'Spa Pump') {
      spaOn = status !== 'Off';
      notify('CirculationUpdate', { bodies: bodies.map((each) => ({ id: each, is_active: each === 'Pool' || spaOn })) });
    }
    notify('ButtonStateChange', { button_id: id, status, label: button.label });
  };
  await page.route('**/api/equipment/commands/*', (route) => route.fulfill({ json: { command_id: route.request().url().split('/').pop(), state: 'Queued' } }));
  await page.route('**/api/equipment/circulation', (route) => {
    if (pool.failWater) return route.fulfill({ status: 503, json: { error: 'not available' } });
    if (pool.cooldown && route.request().postDataJSON().mode === 'pool') {
      // The panel accepts the command, but the spa stays on until the heater is cool.
      commands.push('water:pool');
      coolingDown = true;
      notify('CirculationUpdate', { heater_cooldown: true, panel_activity: 'HeaterCooldown', bodies: bodies.map((id) => ({ id, is_active: id === 'Spa' })) });
      return route.fulfill({ json: { command_id: 'cooldown' } });
    }
    return changeCirculation(route);
  });
  const changeCirculation = (route: any) => accept(route, `water:${route.request().postDataJSON().mode}`, () => {
    spaOn = route.request().postDataJSON().mode === 'spa';
    notify('CirculationUpdate', { bodies: bodies.map((id) => ({ id, is_active: (id === 'Spa') === spaOn })) });
  });
  await page.route('**/api/equipment/heater', (route) => {
    if (pool.failHeater) return route.fulfill({ status: 503, json: { error: 'not available' } });
    const { enable } = route.request().postDataJSON();
    return accept(route, `heater:${enable}`, () => setStatus('b1', enable ? 'Heating' : 'Off'));
  });
  await page.route('**/api/equipment/buttons/*', (route) => {
    const id = route.request().url().split('/').pop()!;
    const button = buttons.find((each) => each.id === id)!;
    if (pool.separate && pool.cooldown && button.label === 'Spa Pump' && button.status !== 'Off') {
      // The panel reports the pump as on until the heater is cool.
      commands.push('toggle:Spa Pump');
      coolingDown = true;
      notify('CirculationUpdate', { heater_cooldown: true, panel_activity: 'HeaterCooldown', bodies: bodies.map((each) => ({ id: each, is_active: true })) });
      return route.fulfill({ json: { command_id: 'cooldown' } });
    }
    if (coolingDown && button.device_type === 'Pump') {
      commands.push('toggle:Filter Pump');
      return route.fulfill({ json: { command_id: 'pump-off' } });
    }
    return accept(route, `toggle:${button.label}`, () => setStatus(id, button.status === 'Off' ? 'On' : 'Off'));
  });
  await page.route('**/api/equipment/setpoints', (route) => {
    const { spa } = route.request().postDataJSON();
    commands.push(`setpoint:${spa}`);
    spaTarget = spa;
    return route.fulfill({ json: { spa: { status: 'success', celsius: spa } } });
  });
  // The old address, which must still work.
  await page.goto('/#simple');
  await expect(page.locator('.simple-view')).toBeVisible();
  return commands;
}

const poolCard = (page: Page) => page.locator('.simple-card:not(.simple-card--spa)');
const spa = (page: Page) => page.locator('.simple-card--spa');

test('shows the temperature, okay water, and only the useful equipment', async ({ page }) => {
  await openWith(page, { ph: 7.5, orp: 720 });
  await expect(poolCard(page).locator('.simple-temp')).toHaveText('28°C');
  await expect(page.locator('.simple-water-title')).toHaveText('The water is okay');
  await expect(page.locator('.simple-water-problem')).toHaveCount(0);
  await expect(page.locator('.simple-tile-name')).toHaveText(['Pool Light', 'Spa Jets']);
  await expect(page.locator('nav.app-nav')).toBeHidden();
});

test('tells what is wrong with the water', async ({ page }) => {
  await openWith(page, { salt: 2300 });
  await expect(page.locator('.simple-water-title')).toHaveText('The water needs attention');
  await expect(page.locator('.simple-water-problem')).toHaveText(['Salt is low (2,300 ppm)']);
});

test('names the values that are not measured', async ({ page }) => {
  await openWith(page);
  await expect(page.locator('.simple-water-title')).toHaveText('No water problems found');
  await expect(page.locator('.simple-water')).toContainText('Not measured here: pH, sanitizer level');
});

test('without a measurement, does not say that the water is okay', async ({ page }) => {
  await openWith(page, { salt: 0 });
  await expect(page.locator('.simple-water-title')).toHaveText('Water quality is not measured');
});

test('starts the spa in order, and turns everything off again', async ({ page }) => {
  const commands = await openWith(page);
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect(spa(page)).toContainText('Heating to 38°C', { timeout: 15_000 });
  expect(commands).toEqual(['water:spa', 'heater:true']);

  await spa(page).getByRole('button', { name: 'Turn off the spa' }).click();
  await expect(spa(page).locator('.simple-rest-title')).toHaveText('Off', { timeout: 15_000 });
  // The pool light has no connection with the spa, so it stays on.
  expect(commands.slice(2)).toEqual(['heater:false', 'toggle:Spa Jets', 'water:pool']);
});

test('starts the selected equipment with the spa, but not equipment that is on already', async ({ page }) => {
  const commands = await openWith(page, { spaOn: ['Aux5', 'Pool Light'] });
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect.poll(() => commands, { timeout: 15_000 }).toEqual(['water:spa', 'heater:true', 'toggle:Aux5']);
});

test('starts the selected equipment when the heater fails, but not when the water step fails', async ({ page }) => {
  test.setTimeout(90_000);
  const withoutHeater = await openWith(page, { spaOn: ['Aux5'], failHeater: true });
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect.poll(() => withoutHeater, { timeout: 30_000 }).toEqual(['water:spa', 'toggle:Aux5']);

  await page.unrouteAll();
  await page.goto('about:blank');
  const withoutWater = await openWith(page, { spaOn: ['Aux5'], failWater: true });
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect(spa(page).getByRole('button', { name: 'Try again' })).toBeVisible({ timeout: 30_000 });
  expect(withoutWater).toEqual([]);
});

test('turning the spa off during a heater cooldown is not a failure', async ({ page }) => {
  const commands = await openWith(page, { cooldown: true });
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await spa(page).getByRole('button', { name: 'Turn off the spa' }).click();
  await expect(spa(page).getByText('Heater cooling down')).toBeVisible();
  await expect(spa(page).getByRole('button', { name: 'Try again' })).toBeHidden();
  const timesSent = () => commands.filter((command) => command === 'water:pool').length;
  expect(timesSent()).toBe(1);

  // The first command can be lost, so another press goes to the server.
  await spa(page).getByRole('button', { name: 'Turn off the spa' }).click();
  await expect.poll(timesSent).toBe(2);
  await expect(spa(page).getByRole('button', { name: 'Try again' })).toBeHidden();

  await page.goto('/#dashboard');
  await expect(page.getByText('Heater cooldown: the panel keeps the pump on')).toBeVisible();
  await page.locator('.circ-seg').getByRole('button', { name: 'Pool' }).click();
  await expect.poll(timesSent).toBe(3);

  const pump = page.locator('.eq-control', { hasText: 'Filter Pump' });
  await pump.click();
  await expect(pump.locator('.cmd-spinner-overlay')).toBeVisible();
  await pump.click();
  await expect.poll(() => commands.filter((command) => command === 'toggle:Filter Pump').length).toBe(2);
});

test('changes the target temperature by one degree', async ({ page }) => {
  const commands = await openWith(page);
  await spa(page).getByRole('button', { name: 'Decrease' }).click();
  await expect(spa(page).locator('.simple-target-value')).toHaveText('37°C');
  await spa(page).getByRole('button', { name: 'Increase' }).click();
  await expect(spa(page).locator('.simple-target-value')).toHaveText('38°C');
  expect(commands).toEqual(['setpoint:37', 'setpoint:38']);
});

test('in Fahrenheit, one press is one degree', async ({ page }) => {
  // The other temperatures are whole in both units, so only the target tells the unit of the panel.
  const commands = await openWith(page, { fahrenheit: true, whole: true, spaTarget: (101 - 32) / 1.8 });
  await expect(spa(page).locator('.simple-target-value')).toHaveText('101°F');
  await spa(page).getByRole('button', { name: 'Increase' }).click();
  await expect(spa(page).locator('.simple-target-value')).toHaveText('102°F');
  await expect.poll(() => commands.length).toBe(1);
  expect(Number(commands[0].split(':')[1]) * 1.8 + 32).toBeCloseTo(102, 5);
});

test('a panel with Celsius always gets whole degrees Celsius', async ({ page }) => {
  const commands = await openWith(page, { fahrenheit: true, spaTarget: 38 });
  await expect(spa(page).locator('.simple-target-value')).toHaveText('100.4°F');
  await spa(page).getByRole('button', { name: 'Increase' }).click();
  await expect(spa(page).locator('.simple-target-value')).toHaveText('102.2°F');
  expect(commands).toEqual(['setpoint:39']);
});

test('shows when the spa is ready', async ({ page }) => {
  await openWith(page, { spaTemp: 38 });
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect(spa(page)).toContainText('The spa is ready', { timeout: 15_000 });
});

test('with one pump, the pool or the spa rests', async ({ page }) => {
  await openWith(page, { spaTemp: null, poolTemp: null });
  const pool = page.locator('.simple-card').first();
  await expect(spa(page)).toHaveClass(/is-resting/);
  await expect(spa(page).locator('.simple-rest-title')).toHaveText('Off');
  await expect(page.locator('.simple-cards').getByText('--', { exact: true }).filter({ visible: true })).toHaveCount(0);
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect(pool).toHaveClass(/is-resting/, { timeout: 15_000 });
  await expect(spa(page)).not.toHaveClass(/is-resting/);
  await expect(page.locator('.simple-cards').getByText('--', { exact: true }).filter({ visible: true })).toHaveCount(0);
  await expect(pool).toContainText('Spa active');
  await expect(pool.getByRole('button')).toHaveCount(0);
  await spa(page).getByRole('button', { name: 'Turn off the spa' }).click();
  await expect(spa(page)).toHaveClass(/is-resting/, { timeout: 25_000 });
});

test('with two pumps, the pool and the spa both stay normal', async ({ page }) => {
  const commands = await openWith(page, { separate: true });
  await expect(page.locator('.is-resting')).toHaveCount(0);
  await expect(poolCard(page).locator('.simple-temp')).toHaveText('28°C');
  await expect(spa(page).locator('.simple-temp')).toHaveText('30°C');
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect.poll(() => commands, { timeout: 15_000 }).toEqual(['toggle:Spa Pump', 'heater:true']);
  await expect(page.locator('.is-resting')).toHaveCount(0);
  await spa(page).getByRole('button', { name: 'Turn off the spa' }).click();
  // The pool pump and the pool do not change.
  await expect.poll(() => commands.slice(2), { timeout: 15_000 }).toEqual(['heater:false', 'toggle:Spa Jets', 'toggle:Spa Pump']);
});

test('with two pumps, says that the heater of the spa cools down', async ({ page }) => {
  const commands = await openWith(page, { separate: true, cooldown: true });
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect.poll(() => commands, { timeout: 15_000 }).toEqual(['toggle:Spa Pump', 'heater:true']);
  await spa(page).getByRole('button', { name: 'Turn off the spa' }).click();
  await expect(spa(page)).toContainText('Heater cooling down', { timeout: 25_000 });
  await expect(spa(page).locator('li.is-failed')).toHaveCount(0);
  expect(commands.slice(2)).toEqual(['heater:false', 'toggle:Spa Jets', 'toggle:Spa Pump']);
});

test('a step that fails stays on the screen with its name', async ({ page }) => {
  test.setTimeout(60_000);
  await openWith(page, { failHeater: true });
  await spa(page).getByRole('button', { name: 'Start the spa' }).click();
  await expect(spa(page)).toContainText('Some steps did not finish', { timeout: 30_000 });
  await expect(spa(page).locator('li.is-failed')).toContainText('Turn on the spa heater');
  await expect(spa(page).getByRole('button', { name: 'Try again' })).toBeEnabled();
});

test('adapts to a pool without a spa, and to a spa without a pool', async ({ page }) => {
  await openWith(page, { bodies: ['Pool'] });
  await expect(poolCard(page).locator('.simple-temp')).toBeVisible();
  await expect(spa(page)).toHaveCount(0);

  await page.unrouteAll();
  await page.goto('about:blank');
  await openWith(page, { bodies: ['Spa'] });
  await expect(poolCard(page).locator('.simple-temp')).toHaveCount(0);
  await expect(spa(page)).toBeVisible();
});

test('does not ask a person who cannot save the answer', async ({ page }) => {
  await page.route('**/api/auth/me', (route) => route.fulfill({ json: {
    posture: 'enabled', id: 'panel', username: 'panel', authenticated: true, groups: [],
    entitlements: ['equipment.view', 'schedules.view', 'prefs.self', 'equipment.control.aux:*'],
  } }));
  await openWith(page, { setup: true });
  await expect(page.locator('.simple-tile-name')).toHaveText(['Pool Light', 'Spa Jets']);
  await expect(page.locator('.simple-setup')).toHaveCount(0);

  await page.goto('/#settings');
  const card = page.locator('#settings-simple');
  await expect(card.getByRole('checkbox', { name: 'Start with this screen on this device' })).toBeVisible();
  await expect(card.locator('.simple-choices')).toHaveCount(0);
});

test('asks once to confirm what it found', async ({ page }) => {
  await openWith(page, { setup: true });
  const setup = page.locator('.simple-setup');
  await expect(setup).toContainText('Found: a pool and a spa.');
  await expect(page.locator('.simple-cards')).toBeHidden();
  await expect(setup.getByRole('checkbox', { name: 'Pool Light: Show' })).toBeChecked();
  await expect(setup.getByRole('checkbox', { name: 'Spa Jets: Turn off with the spa' })).toBeChecked();
  await expect(setup.getByRole('checkbox', { name: 'Spa Jets: Turn on with the spa' })).not.toBeChecked();
  await setup.getByRole('checkbox', { name: 'Aux5: Show' }).check();
  await setup.getByRole('button', { name: 'Use this screen' }).click();
  await expect(page.locator('.simple-tile-name')).toHaveText(['Pool Light', 'Spa Jets', 'Aux5']);

  // The server keeps the answer, so the question does not come back.
  await page.reload();
  await expect(page.locator('.simple-tile-name')).toHaveText(['Pool Light', 'Spa Jets', 'Aux5']);
  await expect(setup).toHaveCount(0);
});

test('the user selects the order of the equipment, and an open screen follows it', async ({ page }) => {
  await page.clock.install();
  await openWith(page);
  await expect(page.locator('.simple-tile-name')).toHaveText(['Pool Light', 'Spa Jets']);

  await page.goto('/#settings');
  const card = page.locator('#settings-simple');
  const names = card.locator('.simple-choice-name > span:last-child');
  await expect(names).toHaveText(['Pool Light', 'Spa Jets', 'Cleaner', 'Aux5']);
  await expect(card.getByRole('button', { name: 'Pool Light: Move up' })).toBeDisabled();
  await expect(card.getByRole('button', { name: 'Aux5: Move down' })).toBeDisabled();
  await card.getByRole('checkbox', { name: 'Aux5: Show' }).check();
  // Quick presses. The focus stays with the button, so the keyboard can continue.
  const up = card.getByRole('button', { name: 'Aux5: Move up' });
  await up.press('Enter');
  await expect(up).toBeFocused();
  await up.press('Enter');
  await up.press('Enter');
  await expect(names).toHaveText(['Aux5', 'Pool Light', 'Spa Jets', 'Cleaner']);
  await expect(card.getByRole('button', { name: 'Aux5: Move down' })).toBeFocused();

  // The server keeps the order.
  await page.goto('/#quick-controls');
  await page.reload();
  const tiles = page.locator('.simple-tile-name');
  await expect(tiles).toHaveText(['Aux5', 'Pool Light', 'Spa Jets']);

  // A different device changes it. New equipment, here Aux5, comes last.
  await page.evaluate(() => fetch('/api/preferences', { method: 'PUT', body: JSON.stringify({ ui: { simple: { confirmed: true, show: { Aux5: true }, order: ['Gone', 'Spa Jets', 'Pool Light'] } } }) }));
  await page.clock.runFor(61_000);
  await expect(tiles).toHaveText(['Spa Jets', 'Pool Light', 'Aux5']);
});

test('the setup for a pool without a spa does not ask about a spa', async ({ page }) => {
  await openWith(page, { bodies: ['Pool'], setup: true });
  await expect(page.locator('.simple-setup')).toContainText('Found: a pool.');
  await expect(page.locator('.simple-setup')).not.toContainText(/Turn o(n|ff) with the spa/, { useInnerText: true });
});

test('a device can start with Quick Controls', async ({ page }) => {
  await openWith(page);
  await page.goto('/#settings');
  await page.locator('#settings-simple').getByRole('checkbox', { name: 'Start with this screen on this device' }).check();
  await page.goto('about:blank');
  await page.goto('/');
  await expect(page.locator('.simple-view')).toBeVisible();
  await page.getByRole('link', { name: 'All controls' }).click();
  await expect(page.locator('nav.app-nav')).toBeVisible();
});

test('the house icon opens Quick Controls', async ({ page }) => {
  await openWith(page, {});
  await page.locator('.simple-link').click();
  await expect(page.locator('.dash-view')).toBeVisible();
  await page.getByRole('button', { name: 'Quick Controls' }).click();
  await expect(page.locator('.simple-view')).toBeVisible();
  await expect(page).toHaveURL(/#quick-controls$/);
  await expect(page.locator('nav.app-nav')).toBeHidden();
});
