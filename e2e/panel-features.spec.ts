import { test, expect, Page } from '@playwright/test';

/**
 * E2E: the panel features card in Settings. The API is stubbed, because the
 * replay has no panel with a revision that is too old.
 */

// The service worker proxies /api fetches, which Playwright cannot intercept.
test.use({ serviceWorkers: 'block' });

type Feature = { id: string; minimum_revision: string; support: string; evidence: string; evidence_revision: string; selected: string; active: boolean; locked: boolean; disturbs_iaqualink: boolean };

function feature(id: string, minimum_revision: string, changes: Partial<Feature> = {}): Feature {
  return { id, minimum_revision, support: 'supported', evidence: 'tested', evidence_revision: 'T', selected: 'auto', active: true, locked: false, disturbs_iaqualink: false, ...changes };
}

// A panel with REV R: it has a fast touch panel, but not the one-message commands.
function oldPanel(): Feature[] {
  const too_old = { support: 'too_old', active: false };
  return [
    feature('fast_touch_panel', 'Q'),
    feature('direct_setpoints', 'T', too_old),
    feature('direct_switching', 'T', too_old),
    feature('change_notices', 'T', { ...too_old, locked: true }),
    feature('clock_correction', 'I'),
    feature('spa_link_editing', 'I'),
  ];
}

async function stubFeatures(page: Page, features: Feature[], answer: object = {}) {
  const puts: { features: Record<string, string>; accept_risk: boolean }[] = [];
  const state = { revision: 'REV R', can_send: true, change_blocked: null, restart_required: false, features, ...answer };
  await page.route('**/api/panel-features', async (route) => {
    if (route.request().method() === 'PUT') {
      const body = route.request().postDataJSON();
      puts.push(body);
      for (const item of state.features) item.selected = body.features[item.id] ?? item.selected;
      state.restart_required = true;
      await route.fulfill({ json: { restart_required: true } });
      return;
    }
    await route.fulfill({ json: state });
  });
  return puts;
}

test('a feature turns on for a panel that is too old, only after the risk is accepted', async ({ page }) => {
  const puts = await stubFeatures(page, oldPanel());
  await page.goto('/#settings');

  const card = page.locator('#settings-panel-features');
  const save = card.getByRole('button', { name: 'Save' });
  const accept = card.getByLabel('I accept that this can fail');
  await expect(card.getByText('Your panel: REV R')).toBeVisible();
  await expect(card.getByLabel('Change notices')).toBeDisabled();
  await expect(accept).toBeHidden();
  await expect(save).toBeDisabled();

  await card.getByLabel('One-message set points').selectOption('on');
  await expect(accept).toBeVisible();
  await expect(save).toBeDisabled();

  await accept.check();
  await save.click();
  await expect(card.getByRole('status')).toHaveText('To use the new selection, restart the app.');
  await expect(card.getByLabel('One-message set points')).toHaveValue('on');
  await expect(accept).toBeHidden();
  expect(puts).toEqual([{ features: { direct_setpoints: 'on' }, accept_risk: true }]);
});

test('a feature that disturbs a real iAqualink turns on only after the risk is accepted', async ({ page }) => {
  const features = oldPanel();
  Object.assign(features[0], { disturbs_iaqualink: true, active: false });
  const puts = await stubFeatures(page, features);
  await page.goto('/#settings');

  const card = page.locator('#settings-panel-features');
  await expect(card.getByText('Off with Automatic, because your panel also has a real iAqualink.')).toBeVisible();
  await card.getByLabel('Fast touch panel').selectOption('on');
  await expect(card.getByText('This feature can take the status pages of your real iAqualink.')).toBeVisible();
  await expect(card.getByText('The revision of your panel is not known to support it.')).toBeHidden();
  await expect(card.getByRole('button', { name: 'Save' })).toBeDisabled();

  await card.getByLabel('I accept that this can fail').check();
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(card.getByRole('status')).toBeVisible();
  expect(puts).toEqual([{ features: { fast_touch_panel: 'on' }, accept_risk: true }]);
});

test('a change without a risk needs no acceptance', async ({ page }) => {
  const puts = await stubFeatures(page, oldPanel());
  await page.goto('/#settings');

  const card = page.locator('#settings-panel-features');
  await card.getByLabel('Clock correction').selectOption('off');
  await expect(card.getByLabel('I accept that this can fail')).toBeHidden();
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(card.getByLabel('Clock correction')).toHaveValue('off');
  expect(puts).toEqual([{ features: { clock_correction: 'off' }, accept_risk: false }]);
});

test('without the fast touch panel, the features that use it cannot be on', async ({ page }) => {
  const features = oldPanel();
  features[1].selected = 'on';
  const puts = await stubFeatures(page, features);
  await page.goto('/#settings');

  const card = page.locator('#settings-panel-features');
  await card.getByLabel('Fast touch panel').selectOption('off');
  await expect(card.getByLabel('One-message on/off commands')).toBeDisabled();
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(card.getByRole('status')).toBeVisible();
  expect(puts).toEqual([{ features: { fast_touch_panel: 'off', direct_setpoints: 'auto' }, accept_risk: false }]);
});

test('an error of the server is on the card, and the choice stays', async ({ page }) => {
  await page.route('**/api/panel-features', (route) => (route.request().method() === 'PUT'
    ? route.fulfill({ status: 409, json: { error: 'locked', code: 'setting_locked' } })
    : route.fulfill({ json: { revision: null, can_send: true, change_blocked: null, restart_required: false, features: oldPanel() } })));
  await page.goto('/#settings');

  const card = page.locator('#settings-panel-features');
  await expect(card.getByText('The app does not know the revision of your panel yet.')).toBeVisible();
  await card.getByLabel('Spa Link button changes').selectOption('off');
  await card.getByRole('button', { name: 'Save' }).click();
  await expect(card.getByText('The command line sets this value.', { exact: false }).last()).toBeVisible();
  await expect(card.getByLabel('Spa Link button changes')).toHaveValue('off');
});

test('the server reports the features in listen-only mode', async ({ page }) => {
  await page.goto('/#settings');
  const card = page.locator('#settings-panel-features');
  await expect(card.getByText('The app only listens now')).toBeVisible();
  await expect(card.getByLabel('Fast touch panel')).toHaveValue('auto');
});
