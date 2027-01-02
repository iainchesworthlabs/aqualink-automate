import { test, expect, type Page } from '@playwright/test';

/**
 * E2E — the upgrade of the wall panels from Settings. The test plays a wall panel: it sends the reports that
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
  await expect(card(page).getByRole('button')).toBeHidden();

  await report(page, { problem: 'returned', handled: upgrade.request });
  await expect(card(page)).toContainText('the panel went back to its previous version', { timeout: 10_000 });
  await expect(card(page).getByRole('button')).toBeVisible();

  await report(page, { version });
  await expect(card(page)).toContainText('Same version as the app', { timeout: 10_000 });
  await expect(card(page).getByRole('button')).toBeHidden();
});

test('the app compares versions correctly', async ({ page }) => {
  await page.goto('/#settings');
  const sorted = ['0.17.9', '0.18.0-beta.5', '0.18.0-rc.9', '0.18.0-rc.10', '0.18.0', '0.18.1', '1.0.0'];
  expect(await page.evaluate((versions) => [...versions].reverse()
    .sort((window as unknown as { compareVersions: (a: string, b: string) => number }).compareVersions), sorted)).toEqual(sorted);
});
