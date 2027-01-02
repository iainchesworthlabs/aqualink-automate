import { test, expect, type Page } from '@playwright/test';

/**
 * E2E — the list of the kiosks and wall panels in Settings, and the upgrade of a panel. The test plays a wall panel: it sends the reports that
 * panel/system/reporting.py sends.
 */

// A build without a version tag, as in a pull request, has the version 0.0.0-dev. The panel must be older than that.
const OLD_VERSION = '0.0.0-beta.1';
const ID = '0123456789abcdef0123456789abcdef';
const card = (page: Page) => page.locator('#settings-wall-panels');

const report = async (page: Page, values: object = {}) => {
  const answer = await page.request.post('/api/wall-panels/report', {
    data: { id: ID, version: OLD_VERSION, phase: 'idle', percent: 0, problem: '', handled: '', ...values },
  });
  expect(answer.status()).toBe(200);
  return (await answer.json()).upgrade;
};

test('a person upgrades an old wall panel from Settings', async ({ page }) => {
  const version = (await (await page.request.get('/api/version')).json()).software_version.version;
  expect(await report(page)).toBeNull();
  await page.goto('/#settings');
  await expect(card(page)).toContainText(OLD_VERSION);
  await expect(card(page)).toContainText('Older than the app');

  await card(page).getByRole('button', { name: `Upgrade to ${version}` }).click();
  await expect(card(page)).toContainText('The panel gets the request in less than one minute.');
  const upgrade = await report(page);
  expect(upgrade.version).toBe(version);

  expect(await report(page, { phase: 'loading', percent: 42, handled: upgrade.request })).toBeNull();
  await expect(card(page)).toContainText('The panel installs the new version: 42 %', { timeout: 10_000 });
  await expect(card(page).getByRole('button', { name: /^Upgrade to/ })).toBeHidden();

  await report(page, { problem: 'returned', handled: upgrade.request });
  await expect(card(page)).toContainText('the panel went back to its previous version', { timeout: 10_000 });
  await expect(card(page).getByRole('button', { name: /^Upgrade to/ })).toBeVisible();

  await report(page, { version });
  await expect(card(page)).toContainText('Same version as the app', { timeout: 10_000 });
  await expect(card(page).getByRole('button', { name: /^Upgrade to/ })).toBeHidden();
});

test('a person names a panel, and cannot lock the address that they use', async ({ page }) => {
  await report(page);
  await page.goto('/#settings');
  const row = card(page).locator('.wall-panel-row').filter({ hasText: '0.0.0-beta.1' });
  await expect(row).toContainText('127.0.0.1');
  await row.getByRole('button', { name: 'Rename' }).click();
  await card(page).getByRole('textbox').locator('visible=true').fill('Gym');
  await card(page).getByRole('button', { name: 'Save' }).locator('visible=true').click();
  await expect(row).toContainText('Gym');
  await expect(row.getByRole('button', { name: 'Lock' })).toBeDisabled();
  expect((await page.request.patch(`/api/wall-panels/${ID}`, { data: { locked: true } })).status()).toBe(409);
  await expect(row.getByRole('button', { name: 'Remove' })).toBeHidden();
  expect((await page.request.delete(`/api/wall-panels/${ID}`)).status()).toBe(409);
});

test('a browser that starts with Quick Controls is in the list', async ({ page }) => {
  await page.goto('/#settings');
  await page.evaluate(() => { (window as unknown as { Alpine: { store: (name: string) => { startHere: boolean } } }).Alpine.store('simple').startHere = true; });
  await expect(card(page).locator('.wall-panel-row').filter({ hasText: 'Browser' })).toContainText('Connected', { timeout: 15_000 });
});

test('a locked screen shows the pool, and cannot control it', async ({ page }) => {
  await page.route('**/api/auth/me', async (route) => {
    const answer = await route.fetch();
    await route.fulfill({ json: { ...(await answer.json()), locked: true } });
  });
  await page.goto('/#dashboard');
  await expect(page.locator('#locked-banner')).toBeVisible();
  const permitted = (action: string) => page.evaluate((name) => (window as unknown as { Alpine: { store: (name: string) => { can: (action: string) => boolean } } })
    .Alpine.store('auth').can(name), action);
  expect(await permitted('equipment.view')).toBe(true);
  expect(await permitted('equipment.control.aux')).toBe(false);
});

test('the app compares versions correctly', async ({ page }) => {
  await page.goto('/#settings');
  const sorted = ['0.17.9', '0.18.0-beta.5', '0.18.0-rc.9', '0.18.0-rc.10', '0.18.0', '0.18.1', '1.0.0'];
  expect(await page.evaluate((versions) => [...versions].reverse()
    .sort((window as unknown as { compareVersions: (a: string, b: string) => number }).compareVersions), sorted)).toEqual(sorted);
});
