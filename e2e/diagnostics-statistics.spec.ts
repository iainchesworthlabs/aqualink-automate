import { test, expect } from '@playwright/test';

/**
 * Each update of the statistics draws the figures and the graph again. A slow device, such as a wall panel, must not do
 * that for each frame, or the page cannot answer a touch.
 */
test('many statistics frames give few updates, and the newest values show', async ({ page }) => {
  // The live frames of the server must not count.
  await page.routeWebSocket('**/ws/equipment/stats', () => {});
  await page.goto('/#diagnostics');
  await page.waitForFunction(() => (window as any).Alpine?.store('ws')?.statsConnected);

  const result = await page.evaluate(async () => {
    const store = (window as any).Alpine.store('stats');
    let updates = 0;
    window.addEventListener('stats-updated', () => { updates += 1; });
    for (let count = 1; count <= 60; count += 1) {
      store.handleEvent({ type: 'StatisticsUpdate', payload: { message_counts: [{ id: 1, name: 'Probe', count }] } });
      await new Promise((resolve) => setTimeout(resolve, 20));
    }
    await new Promise((resolve) => setTimeout(resolve, 2500));
    return { updates, count: store.messageCounts[0].count };
  });

  expect(result.count).toBe(60);
  expect(result.updates).toBeGreaterThanOrEqual(2);
  expect(result.updates).toBeLessThanOrEqual(4);
});
