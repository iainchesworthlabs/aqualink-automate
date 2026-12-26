import { test, expect, Page } from '@playwright/test';

/**
 * E2E: the Spa Link card in Settings. The API is stubbed, because the server
 * can change the buttons only with a panel and with --jandy-spa-link-editing.
 */

// The service worker proxies /api fetches, which Playwright cannot intercept.
test.use({ serviceWorkers: 'block' });

// The panel shows only the name on a button, also when more than one function has it.
const NAMES = ['Spa', 'Spa Heat', 'Spa Jets', 'Swim Jet', 'Swim Jet', 'Swim Jet', 'Pool Light', 'Air Blower'];
const FUNCTIONS = ['Filter Pump', 'Spa', 'Spa Heat', 'Spa Jets', 'Air Blower', 'Swim Jet (1)', 'Swim Jet (2)', 'Swim Jet (3)', 'Pool Light', 'All OFF'];

function state(status: string, functions: string[], names: (string | null)[] = NAMES) {
  return { can_edit: true, status, functions, buttons: names.map((name, index) => ({ button: index + 1, function: name, requested: null })) };
}

async function stubSpaLink(page: Page, answers: object[]) {
  const posts: object[] = [];
  await page.route('**/api/equipment/spa-link', async (route) => {
    if (route.request().method() === 'POST') {
      posts.push(route.request().postDataJSON());
      await route.fulfill({ status: 202, json: answers.length > 1 ? answers.shift() : answers[0] });
      return;
    }
    await route.fulfill({ json: answers.length > 1 ? answers.shift() : answers[0] });
  });
  return posts;
}

test('a button changes after the panel was read', async ({ page }) => {
  const changed = [...NAMES];
  changed[3] = 'Swim Jet (2)';
  const posts = await stubSpaLink(page, [
    state('idle', [], NAMES.map(() => null)),
    state('reading', []),
    state('done', FUNCTIONS),
    state('writing', FUNCTIONS),
    state('writing', FUNCTIONS),
    state('done', FUNCTIONS, changed),
  ]);
  await page.goto('/#settings');

  const card = page.locator('#settings-spa-link');
  const save = card.getByRole('button', { name: 'Save' });
  await expect(card.getByLabel('Button 4')).toBeDisabled();
  await expect(save).toBeDisabled();

  await card.getByRole('button', { name: 'Read from panel' }).click();
  await expect(card.getByLabel('Button 4')).toHaveValue('Swim Jet');
  await expect(card.getByText('more than one function with the same name')).toBeVisible();
  await expect(save).toBeDisabled();

  await card.getByLabel('Button 4').selectOption('Swim Jet (2)');
  await save.click();
  await expect(card.getByRole('status')).toHaveText('The app changes the buttons.');
  await expect(card.getByRole('status')).toHaveText('The panel shows these functions.');
  await expect(card.getByLabel('Button 4')).toHaveValue('Swim Jet (2)');
  await expect(save).toBeDisabled();
  expect(posts).toEqual([{ action: 'read' }, { action: 'assign', buttons: [{ button: 4, function: 'Swim Jet (2)' }] }]);
});

test('an error of the server is on the card, and the choice stays', async ({ page }) => {
  await page.route('**/api/equipment/spa-link', (route) => (route.request().method() === 'POST'
    ? route.fulfill({ status: 409, json: { error: 'busy', code: 'spaside_controller_busy' } })
    : route.fulfill({ json: state('done', FUNCTIONS) })));
  await page.goto('/#settings');

  const card = page.locator('#settings-spa-link');
  await card.getByLabel('Button 8').selectOption('All OFF');
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(card.getByText('A controller operation is in progress.')).toBeVisible();
  await expect(card.getByLabel('Button 8')).toHaveValue('All OFF');
});

test('the card is hidden when the server cannot change the buttons', async ({ page }) => {
  await page.goto('/#settings');
  await expect(page.locator('#settings-energy')).toBeVisible();
  await expect(page.locator('#settings-spa-link')).toBeHidden();
});
