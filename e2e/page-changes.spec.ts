import { test, expect } from '@playwright/test';

// The requests of a service worker do not go through page.route().
test.use({ serviceWorkers: 'block' });

const SETTINGS = '.settings-card';

test('the menu shows the selected page before the page creates the view', async ({ page }) => {
  await page.goto('/');
  const settings = page.locator('.nav-link', { hasText: 'Settings' });
  await expect(settings).toBeVisible();

  const atFirstPaint = await page.evaluate(() => new Promise<{ active?: string; cards: number }>((resolve) => {
    window.addEventListener('hashchange', () => requestAnimationFrame(() => resolve({
      active: document.querySelector('.nav-link.active')?.textContent ?? undefined,
      cards: document.querySelectorAll('.settings-card').length,
    })));
    location.hash = '#settings';
  }));
  expect(atFirstPaint).toEqual({ active: 'Settings', cards: 0 });
  await expect(page.locator(SETTINGS).first()).toBeVisible();
});

test('the menu shows the selected page before a view that is present comes back', async ({ page }) => {
  await page.goto('/#settings');
  await expect(page.locator(SETTINGS).first()).toBeVisible();
  await page.evaluate(() => { location.hash = '#about'; });
  await expect(page.locator(SETTINGS).first()).toBeHidden();

  const atFirstPaint = await page.evaluate(() => new Promise((resolve) => {
    window.addEventListener('hashchange', () => requestAnimationFrame(() => resolve({
      active: document.querySelector('.nav-link.active')?.textContent,
      shown: document.querySelector<HTMLElement>('.settings-card')?.offsetParent !== null,
    })));
    location.hash = '#settings';
  }));
  expect(atFirstPaint).toEqual({ active: 'Settings', shown: false });
  await expect(page.locator(SETTINGS).first()).toBeVisible();
});

test('a slow device creates the other views before the user opens them', async ({ page }) => {
  // Give the time as if the first view needed 5 seconds.
  await page.addInitScript(() => {
    const now = performance.now.bind(performance);
    let calls = 0;
    performance.now = () => now() + 5000 * calls++;
    // Note each view that gets a size before the user opens it.
    const measure = Element.prototype.getBoundingClientRect;
    Element.prototype.getBoundingClientRect = function () {
      const size = measure.call(this);
      const view = this.getAttribute('data-view');
      if (view && size.height > 0) ((window as any).laidOut ??= []).push(view);
      return size;
    };
  });
  await page.goto('/');
  await expect(page.locator(SETTINGS)).not.toHaveCount(0, { timeout: 20_000 });
  await expect.poll(() => page.evaluate(() => (window as any).laidOut), { timeout: 20_000 }).toContain('settings');
  await expect(page.locator(SETTINGS).first()).toBeHidden();
  await expect(page.locator('.nav-link.active')).toHaveText('Dashboard');
  await expect(page.locator('.dash-view')).toBeVisible();
});

test('a fast device creates a view only when the user opens it', async ({ page }) => {
  await page.goto('/');
  await expect(page.locator('.dash-view')).toBeVisible();
  await page.waitForTimeout(8_000);
  await expect(page.locator(SETTINGS)).toHaveCount(0);
});

test('a return to the dashboard does not create the controls again', async ({ page }) => {
  await page.route('**/api/equipment/buttons', (route) => route.fulfill({
    json: { buttons: [{ id: 'light', label: 'Pool Light', display_label: 'Pool Light', status: 'Off', device_type: 'Auxillary', controllable: true }] },
  }));
  await page.goto('/');
  const control = page.locator('.sec-equip .control-grid > :not(template)').first();
  await expect(control).toBeVisible();
  await page.evaluate(() => { (window as any).firstButtons = (window as any).Alpine.raw((window as any).Alpine.store('pool').buttons); });
  await page.evaluate(() => { location.hash = '#about'; });
  await expect(page.locator('.dash-view')).toBeHidden();
  // Within 2 seconds, a page change does not get new data.
  await page.waitForTimeout(2_500);
  const answer = page.waitForResponse('**/api/equipment/buttons');
  await page.evaluate(() => { location.hash = '#dashboard'; });
  await (await answer).finished();
  await page.waitForTimeout(300);
  expect(await page.evaluate(() => {
    const store = (window as any).Alpine.store('pool');
    return { same: (window as any).Alpine.raw(store.buttons) === (window as any).firstButtons, loading: store.buttonsLoading, some: store.buttons.length > 0 };
  })).toEqual({ same: true, loading: false, some: true });
});
