import { test, expect } from '@playwright/test';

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

test('a slow device creates the other views before the user opens them', async ({ page }) => {
  // Give the time as if the first view needed 5 seconds.
  await page.addInitScript(() => {
    const now = performance.now.bind(performance);
    let calls = 0;
    performance.now = () => now() + 5000 * calls++;
  });
  await page.goto('/');
  await expect(page.locator(SETTINGS)).not.toHaveCount(0, { timeout: 20_000 });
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
