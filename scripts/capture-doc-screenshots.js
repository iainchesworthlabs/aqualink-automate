#!/usr/bin/env node
/**
 * Regenerate the documentation screenshots in docs/assets/.
 *
 * The images embedded in README.md, docs/SECURITY.md, docs/usage-and-api.md,
 * docs/index.md and docs/CONTRIBUTING.md are treated like any other doc: when a
 * UI change makes them stale (layout, theme, navigation, new/renamed views,
 * auth screens), re-run this script and commit the refreshed PNGs alongside
 * the change.
 *
 * Everything is driven by the REAL application binary replaying recorded
 * RS-485 fixtures (test/fixtures/*.cap) — the same harness the Playwright e2e
 * suite uses — so the pictures show genuine data paths:
 *   - equipment-rich dashboard  <- onetouch_equipment_toggle.cap
 *   - live chemistry (3200 ppm) <- sample_session.cap (AquaRite session)
 *   - schedules                 <- seeded through the real /api/schedules API
 *   - trends                    <- representative series stubbed at the
 *                                  network layer (the fixtures record no
 *                                  temperature history); keys use the
 *                                  canonical names from trends-view.js
 *   - auth screens              <- --auth-mode enabled against a fresh,
 *                                  throw-away state dir
 *   - setup                     <- no replay: a serial port that does not
 *                                  exist, and a local TCP server as the panel
 *   - Arzopa wall panel         <- its own pages and example data, no binary
 *
 * Usage (from the repo root, Node >= 20 with dev deps installed):
 *
 *   AQUALINK_EXE=<path-to-built-exe> node scripts/capture-doc-screenshots.js
 *   node scripts/capture-doc-screenshots.js --only hero,trends
 *
 * AQUALINK_EXE defaults to build/wt/src/aqualink-automate.exe, matching
 * playwright.config.ts; AQUALINK_DOC_ROOT overrides the web assets served
 * (defaults to this repo's assets/web). Playwright browsers must be
 * installed (`npx playwright install chromium`).
 *
 * Shots: hero, mobile (phone + tablet dashboard), trends, energy, schedules,
 * settings, about (language card, licence/copyright rows, licences card), rtl,
 * auth (wizard + admin + account menu + login), setup (connection test),
 * panel (Arzopa wall panel: first setup, setup page, Quick Controls).
 */
const { chromium } = require('@playwright/test');
const { spawn } = require('node:child_process');
const fs = require('node:fs');
const net = require('node:net');
const os = require('node:os');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const OUT = path.join(ROOT, 'docs', 'assets');
const DOC_ROOT = process.env.AQUALINK_DOC_ROOT ?? path.join(ROOT, 'assets', 'web');
const FIXTURES = path.join(ROOT, 'test', 'fixtures');
const EXE = process.env.AQUALINK_EXE ?? path.join(ROOT, 'build', 'wt', 'src', 'aqualink-automate.exe');
const SCRATCH = fs.mkdtempSync(path.join(os.tmpdir(), 'aqualink-doc-shots-'));

const ONLY = (() => {
  const arg = process.argv.find((a) => a.startsWith('--only'));
  if (!arg) return null;
  const v = arg.includes('=') ? arg.split('=')[1] : process.argv[process.argv.indexOf(arg) + 1];
  return new Set((v ?? '').split(',').map((s) => s.trim()).filter(Boolean));
})();
const want = (name) => !ONLY || ONLY.has(name);

if (!fs.existsSync(EXE)) {
  console.error(`Application binary not found at ${EXE}.\nBuild it first or set AQUALINK_EXE.`);
  process.exit(1);
}

// --replay-filename depends on --dev-mode and every per-channel
// log level (see playwright.config.ts for the full explanation). 'audit' is
// deliberately absent — it is a separate subsystem, not an operational log
// channel, so the binary exposes no --loglevel-audit (matches playwright.config.ts).
const LOG_CHANNELS = [
  'main', 'certificates', 'coroutines', 'developer', 'devices',
  'equipment', 'exceptions', 'messages', 'mqtt', 'navigation', 'options',
  'platform', 'profiling', 'protocol', 'scraping', 'serial', 'signals', 'web',
];

function startApp(port, fixture, extraArgs, logName) {
  const log = fs.createWriteStream(path.join(SCRATCH, logName));
  // Without a fixture: a new installation, which has no connection to a panel.
  const source = fixture ? [
    '--dev-mode',
    '--replay-filename', path.join(FIXTURES, fixture),
    '--jandy-disable-emulation',
    ...LOG_CHANNELS.flatMap((ch) => [`--loglevel-${ch}`, 'info']),
  ] : [];
  const child = spawn(EXE, [
    ...source,
    '--http-port', String(port),
    '--address', '127.0.0.1',
    '--disable-https',
    '--doc-root', DOC_ROOT,
    '--settings-file', path.join(SCRATCH, `${logName}.settings`),
    ...extraArgs,
  ], { cwd: path.dirname(EXE), stdio: ['ignore', 'pipe', 'pipe'], env: { ...process.env, TZ: 'Australia/Melbourne' } });
  child.stdout.pipe(log);
  child.stderr.pipe(log);
  return child;
}

async function waitReady(port, timeoutMs = 90_000) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    try {
      if ((await fetch(`http://127.0.0.1:${port}/`)).ok) return;
    } catch { /* not up yet */ }
    await new Promise((r) => setTimeout(r, 500));
  }
  throw new Error(`app on :${port} not ready after ${timeoutMs}ms`);
}

async function withApp(port, fixture, extraArgs, logName, fn) {
  const app = startApp(port, fixture, extraArgs, logName);
  try {
    await waitReady(port);
    await fn(`http://127.0.0.1:${port}`);
  } finally {
    app.kill();
    await new Promise((r) => setTimeout(r, 2000));
  }
}

async function newPage(browser, baseURL, viewport = { width: 1280, height: 800 }) {
  const ctx = await browser.newContext({
    baseURL,
    viewport,
    deviceScaleFactor: 2,          // crisp on high-DPI doc renderings
    serviceWorkers: 'block',       // so page.route() can stub /api fetches
  });
  return { ctx, page: await ctx.newPage() };
}

const png = (name) => ({ path: path.join(OUT, name) });
const failures = [];
async function shot(name, fn) {
  try {
    await fn();
    console.log(`  ok  ${name}`);
  } catch (e) {
    failures.push(`${name}: ${e.message.split('\n')[0]}`);
    console.log(`  FAIL ${name}: ${e.message.split('\n')[0]}`);
  }
}

// Wait for the dashboard to show live replay data (locale-dependent text —
// call only while the UI is in English).
async function waitLiveDashboard(page) {
  await page.locator('.section-title', { hasText: 'Water Chemistry' }).waitFor({ timeout: 20_000 });
  const saltCard = page.locator('.gauge-card').filter({
    has: page.locator('.gauge-label', { hasText: 'Salt' }),
  });
  await saltCard.locator('.chem-dial-num').filter({ hasText: /\d/ }).waitFor({ timeout: 20_000 });
  await page.waitForTimeout(750);
}

// ---------------------------------------------------------------------------
// Hero dashboard — OneTouch fixture (12 aux devices, temps, setpoints).
async function captureHero(browser) {
  console.log('--- hero dashboard (onetouch_equipment_toggle.cap) ---');
  await withApp(18190, 'onetouch_equipment_toggle.cap', [], 'app-hero.log', async (base) => {
    // Let the replay drain first so a late WS frame cannot undo the DOM
    // patches below.
    await new Promise((r) => setTimeout(r, 12_000));
    const { ctx, page } = await newPage(browser, base, { width: 1280, height: 1500 });
    await shot('aqualink-automate-dashboard.png', async () => {
      await page.goto('/');
      await waitLiveDashboard(page);
      await page.waitForTimeout(1500);
      await page.evaluate(() => {
        // Dismiss any alert toasts so the hero is clean.
        const toasts = document.querySelector('.toast-container');
        if (toasts) toasts.style.display = 'none';
        // The spa is off in this capture; the raw wire value (1 degree) is a
        // pump-off sentinel, so present the honest unknown placeholder.
        for (const el of document.querySelectorAll('*')) {
          if (el.children.length === 0 && /^1°C$/.test(el.textContent.trim())) el.textContent = '--';
        }
      });
      await page.waitForTimeout(300);
      await page.screenshot(png('aqualink-automate-dashboard.png'));
    });
    await ctx.close();
  });
}

// ---------------------------------------------------------------------------
// Responsive dashboard — the same equipment-rich OneTouch fixture as the hero,
// captured at a phone width (bottom tab bar + stacked cards) and a tablet
// portrait width (hamburger drawer). These document the responsive reflow;
// see docs/usage-and-api.md "Responsive layout".
async function captureMobile(browser) {
  console.log('--- responsive dashboard (onetouch_equipment_toggle.cap) ---');
  await withApp(18193, 'onetouch_equipment_toggle.cap', [], 'app-mobile.log', async (base) => {
    // Drain the replay first so a late WS frame can't undo the DOM tidy-ups.
    await new Promise((r) => setTimeout(r, 12_000));

    // Present the pump-off spa sentinel (1°C) as the honest unknown, matching
    // the hero, and hide any alert toasts so the frame is clean.
    const tidy = (page) => page.evaluate(() => {
      const toasts = document.querySelector('.toast-container');
      if (toasts) toasts.style.display = 'none';
      for (const el of document.querySelectorAll('*')) {
        if (el.children.length === 0 && /^1°C$/.test(el.textContent.trim())) el.textContent = '--';
      }
    });

    // Phone: iPhone-ish 390-wide viewport — bottom tab bar, equipment tap-tiles,
    // heater+setpoints, and the CONSOLIDATED chemistry card (which replaces the
    // circular dials on phone), so wait on that card's live value rather than the
    // desktop dials waitLiveDashboard() keys off.
    await shot('aqualink-automate-mobile-dashboard.png', async () => {
      const { ctx, page } = await newPage(browser, base, { width: 390, height: 1180 });
      await page.goto('/');
      await page.locator('.mobile-tab-bar').waitFor({ timeout: 10_000 });
      await page.locator('.chem-compact').waitFor({ timeout: 20_000 });
      await page.locator('.chem-compact .chem-cell-value').filter({ hasText: /\d/ }).first().waitFor({ timeout: 20_000 });
      await page.waitForTimeout(750);
      await tidy(page);
      await page.waitForTimeout(400);
      await page.screenshot(png('aqualink-automate-mobile-dashboard.png'));
      await ctx.close();
    });

    // Tablet portrait: 820-wide — the inline nav collapses to a hamburger, and
    // (like the phone) the compact layout replaces the circular dials with the
    // consolidated chemistry card, so wait on that rather than the dials.
    await shot('aqualink-automate-tablet-dashboard.png', async () => {
      const { ctx, page } = await newPage(browser, base, { width: 820, height: 1180 });
      await page.goto('/');
      await page.locator('nav.app-nav .nav-hamburger').waitFor({ timeout: 10_000 });
      await page.locator('.chem-compact').waitFor({ timeout: 20_000 });
      await page.locator('.chem-compact .chem-cell-value').filter({ hasText: /\d/ }).first().waitFor({ timeout: 20_000 });
      await page.waitForTimeout(750);
      await tidy(page);
      await page.waitForTimeout(400);
      await page.screenshot(png('aqualink-automate-tablet-dashboard.png'));
      await ctx.close();
    });
  });
}

// ---------------------------------------------------------------------------
// Anonymous instance — trends / schedules / settings / about / RTL.
async function captureAnonymous(browser) {
  console.log('--- web-UI views (sample_session.cap) ---');
  const schedulesFile = path.join(SCRATCH, 'schedules.json');
  await withApp(18191, 'sample_session.cap', ['--schedules-file', schedulesFile], 'app-views.log', async (base) => {
    const { ctx, page } = await newPage(browser, base);

    // Representative history series (canonical keys from trends-view.js:
    // temp/* and chem/salt_ppm auto-select; other keys draw as runtime bars).
    const now = Math.floor(Date.now() / 1000);
    const DAY = 24 * 3600;
    const mk = (fn, n = 144) => Array.from({ length: n }, (_, i) => ({
      ts: now - DAY + Math.round((i * DAY) / (n - 1)), value: fn(i / (n - 1)),
    }));
    const onDuring = (ranges) => (x) => (ranges.some(([a, b]) => x >= a && x <= b) ? 1 : 0);
    const series = {
      'temp/pool': { unit: 'C', label: 'Pool', points: mk((x) => +(24.5 + 3.3 * Math.exp(-((x - 0.62) ** 2) / 0.045) + 0.35 * Math.sin(x * 11)).toFixed(1)) },
      'temp/air': { unit: 'C', label: 'Air', points: mk((x) => +(16.5 + 10.5 * Math.exp(-((x - 0.58) ** 2) / 0.035) + 0.5 * Math.sin(x * 17)).toFixed(1)) },
      'chem/salt_ppm': { unit: 'ppm', label: 'Salt', points: mk((x) => Math.round(3255 - 85 * x + 20 * Math.sin(x * 6))) },
      'device/filter_pump': { unit: '', label: 'Filter Pump', points: mk(onDuring([[0.27, 0.46], [0.75, 0.875]]), 288) },
      'device/pool_light': { unit: '', label: 'Pool Light', points: mk(onDuring([[0.82, 0.95]]), 288) },
    };
    await page.route('**/api/history/series*', async (route) => {
      const key = new URL(route.request().url()).searchParams.get('key');
      if (!key) {
        await route.fulfill({ json: Object.entries(series).map(([k, s]) => ({
          key: k, unit: s.unit, label: s.label, name: s.label, count: s.points.length,
          first_ts: s.points[0].ts, last_ts: s.points.at(-1).ts, last_value: s.points.at(-1).value,
        })) });
      } else {
        // Both sets of figures are given; the page reads the one for the kind of series.
        const samples = series[key]?.points ?? [];
        const values = samples.map((p) => p.value);
        // The API returns only the changes of an on/off series.
        const points = key.startsWith('device/') ? samples.filter((p, i) => i > 0 && p.value !== values[i - 1]) : samples;
        await route.fulfill({ json: {
          points,
          summary: { min: Math.min(...values), max: Math.max(...values), avg: values.reduce((a, b) => a + b, 0) / values.length },
          initial: values[0] ?? null,
          on_seconds: Math.round(DAY * values.filter((v) => v === 1).length / values.length),
        } });
      }
    });

    await page.route('**/api/alerts*', (route) => route.fulfill({ json: {
      active: [], history_enabled: true,
      events: [
        { condition: 'salt_low', state: 'cleared', raised_ts: now - 2 * DAY, cleared_ts: now - DAY, detail: '', params: { salt_ppm: 2550, threshold_ppm: 2600 } },
        { condition: 'service_mode', state: 'cleared', raised_ts: now - 6 * DAY, cleared_ts: now - 6 * DAY + 2700, detail: '', params: { mode: 'Service' } },
      ],
    } }));

    // A month of energy totals on fixed dates, so that the picture does not
    // change with the day it is taken: longer pump runs at the weekend, one day
    // that was only partly observed.
    const energyDays = Array.from({ length: 30 }, (_, i) => {
      const date = new Date(Date.UTC(2026, 0, 1 + i));
      const weekend = [0, 6].includes(date.getUTCDay());
      const device = (key, label, watts, hours) => ({
        key, label, kwh: (watts * hours) / 1000, cost: (watts * hours * 0.31) / 1000, runtime_seconds: hours * 3600,
      });
      const devices = [
        device('Filter Pump', 'Filter Pump', 1100, i === 29 ? 3 : (weekend ? 9 : 7)),
        ...(weekend ? [device('Aux1', 'Cleaner', 750, 2)] : []),
        device('Aux5', 'Pool Light', 60, i === 29 ? 0 : 3),
      ];
      const sum = (field) => devices.reduce((total, d) => total + d[field], 0);
      return {
        date: date.toISOString().slice(0, 10), kwh: sum('kwh'), cost: sum('cost'),
        observed_seconds: i === 12 ? 40000 : 86400, complete: i !== 12, devices,
      };
    });
    await page.route('**/api/energy*', (route) => route.fulfill({ json: {
      enabled: true, currency: 'AUD', estimated_watts: 1100, total_kwh: 1204.5, total_cost: 373.4,
      today: '2026-01-30', from: '2026-01-01', to: '2026-01-30',
      devices: [
        { key: 'Filter Pump', label: 'Filter Pump', rated_watts: 1100, active: true },
        { key: 'Aux1', label: 'Cleaner', rated_watts: 750, active: false },
        { key: 'Aux5', label: 'Pool Light', rated_watts: 60, active: false },
      ],
      days: energyDays,
    } }));

    // Schedules that read like a real pool day, addressed at real buttons.
    const buttons = (await (await ctx.request.get(`${base}/api/equipment/buttons`)).json()).buttons ?? [];
    const target = (re, fallback) => (buttons.find((b) => re.test(b.label ?? ''))?.label) ?? fallback;
    // Sunset schedules need a location; Melbourne is an example, not a real site.
    await ctx.request.put(`${base}/api/preferences`, { data: { location: { latitude: -37.81, longitude: 144.96 } } });
    for (const s of [
      { name: 'Pool lights at dusk', enabled: true, trigger: { type: 'sun', event: 'sunset', offset_minutes: -15, days_of_week: 127 }, action: { type: 'button_on', target: target(/light/i, 'Pool Light') } },
      { name: 'Fountain on hot days', enabled: true, trigger: { type: 'weekly', days_of_week: 127, time_local: '14:00' }, conditions: [{ reading: 'air_temp', op: 'above', value: 30, unit: 'C' }], action: { type: 'button_on', target: target(/fountain|waterfall|aux/i, 'Aux1') } },
      { name: 'Morning filtration', enabled: true, days_of_week: 127, time_local: '06:30', action: { type: 'button_toggle', target: target(/pump/i, 'Pool Pump') } },
      { name: 'Evening filtration', enabled: true, days_of_week: 127, time_local: '18:00', action: { type: 'button_toggle', target: target(/pump/i, 'Pool Pump') } },
      { name: 'Weekend spa warm-up', enabled: true, days_of_week: 96, time_local: '16:00', actions: [{ type: 'circulation_mode', target: 'Spa' }, { type: 'spa_setpoint', value: 38 }, { type: 'heater_on', target: 'spa' }] },
    ]) {
      const r = await ctx.request.post(`${base}/api/schedules`, { data: s });
      if (!r.ok()) console.log(`  (schedule seed "${s.name}" -> ${r.status()})`);
    }

    await page.goto('/');
    await waitLiveDashboard(page);

    if (want('trends')) await shot('webui-trends.png', async () => {
      await page.locator('.nav-link', { hasText: 'Trends' }).click();
      await page.waitForTimeout(1500);
      for (const label of ['Filter Pump', 'Pool Light']) {
        const chip = page.locator('.trends-chip', { hasText: label }).first();
        if (await chip.count()) await chip.click().catch(() => {});
      }
      await page.waitForTimeout(1500);
      await page.screenshot(png('webui-trends.png'));
    });

    if (want('energy')) await shot('webui-energy.png', async () => {
      await page.locator('.nav-link', { hasText: 'Trends' }).click();
      const card = page.locator('.energy-card');
      await card.locator('.energy-bar-slot').first().waitFor({ timeout: 10_000 });
      await card.locator('.energy-bar-slot').nth(26).click();
      await page.waitForTimeout(500);
      await card.screenshot(png('webui-energy.png'));
      await page.evaluate(() => window.scrollTo(0, 0));   // the element shot scrolled the page
    });

    if (want('schedules')) await shot('webui-schedules.png', async () => {
      await page.locator('.nav-link', { hasText: 'Schedules' }).click();
      await page.locator('text=Morning filtration').waitFor({ timeout: 10_000 });
      await page.waitForTimeout(500);
      await page.screenshot(png('webui-schedules.png'));
    });

    if (want('settings')) await shot('webui-settings-wall-panels.png', async () => {
      // A report of an old panel, as panel/system/reporting.py sends it.
      await page.request.post('/api/wall-panels/report', {
        data: { id: 'a'.repeat(32), version: '0.17.2', phase: 'idle', percent: 0, problem: '', handled: '' },
      });
      await page.locator('.nav-link', { hasText: 'Settings' }).click();
      const card = page.locator('#settings-wall-panels');
      await card.getByText('Older than the app').waitFor({ timeout: 10_000 });
      await card.screenshot(png('webui-settings-wall-panels.png'));
    });

    if (want('settings')) await shot('webui-settings-language.png', async () => {
      await page.locator('.nav-link', { hasText: 'Settings' }).click();
      await page.locator('text=System Preferences').waitFor({ timeout: 10_000 });
      await page.waitForTimeout(500);
      await page.screenshot(png('webui-settings-language.png'));
    });

    if (want('about')) await shot('webui-about-languages.png', async () => {
      await page.locator('.nav-link', { hasText: 'About' }).click();
      await page.waitForTimeout(750);
      // Only the Language-support card (the software-info card above shows
      // the build's git state, which would churn on every regeneration).
      const card = page.locator('.settings-card, .info-card, section, div')
        .filter({ has: page.getByText('Available languages') }).last();
      await card.screenshot(png('webui-about-languages.png'));
    });

    // The licence and copyright rows sit at the end of the Software-information
    // card, below rows that churn with the build (version, commit, date). Crop to
    // Homepage -> Licence, which are stable, so the picture does not change on
    // every regeneration.
    if (want('about')) await shot('webui-about-licence-line.png', async () => {
      await page.locator('.nav-link', { hasText: 'About' }).click();
      const grid = page.locator('.info-grid').first();
      const first = grid.locator('dt', { hasText: /^Homepage$/ });
      const last = grid.locator('dt', { hasText: /^Licence$/ }).locator('xpath=following-sibling::dd[1]');
      await last.waitFor({ timeout: 10_000 });
      await page.waitForTimeout(750);                 // let /api/version fill the Homepage link
      const [a, b, g, scroll] = await Promise.all([
        first.boundingBox(), last.boundingBox(), grid.boundingBox(),
        page.evaluate(() => ({ x: window.scrollX, y: window.scrollY })),
      ]);
      // Rows sit 8px apart, so the top pad must stay under that or the foot of
      // the Commit Date row (which churns) shows at the crop's upper edge.
      const pad = 14, padTop = 3, padBottom = 10;
      await page.screenshot({
        ...png('webui-about-licence-line.png'),
        fullPage: true,
        clip: {
          x: g.x + scroll.x - pad,
          y: a.y + scroll.y - padTop,
          width: g.width + 2 * pad,
          height: b.y + b.height - a.y + padTop + padBottom,
        },
      });
    });

    // Licences card: static content rendered from scripts/config/
    // third-party-notices.js (so, like the language card, it does not churn
    // with the build's git state). The OFL text is expanded so the picture
    // shows a notice and the licence it sits under together.
    if (want('about')) await shot('webui-about-licences.png', async () => {
      await page.locator('.nav-link', { hasText: 'About' }).click();
      const card = page.locator('.card').filter({ has: page.locator('.about-notice-group') });
      await card.waitFor({ timeout: 10_000 });
      await card.locator('.about-licence-toggle', { hasText: 'SIL Open Font License' }).click();
      // The card is taller than the default viewport; an element shot of
      // something taller than the viewport is stitched while scrolling, which
      // drops the sticky top bar into the middle of the picture. A viewport
      // that holds the whole card avoids the stitching.
      await page.setViewportSize({ width: 1280, height: 2400 });
      try {
        await page.waitForTimeout(500);
        await card.screenshot(png('webui-about-licences.png'));
      } finally {
        await page.setViewportSize({ width: 1280, height: 800 });
      }
    });

    // RTL LAST: switching mirrors ui.locale into the server prefs, so nothing
    // English-dependent may be captured from this instance afterwards.
    if (want('rtl')) await shot('webui-dashboard-arabic-rtl.png', async () => {
      await page.locator('.nav-link, [class*=nav]').first().waitFor();
      await page.evaluate(async () => { await window.Alpine.store('i18n').setLocale('ar'); });
      await page.locator('html[dir="rtl"]').waitFor({ timeout: 10_000 });
      await page.goto('/');
      await page.locator('html[dir="rtl"]').waitFor({ timeout: 10_000 });
      await page.waitForTimeout(2000);
      await page.screenshot(png('webui-dashboard-arabic-rtl.png'));
    });

    await ctx.close();
  });
}

// ---------------------------------------------------------------------------
// Identity-enabled instance — setup wizard, admin overlay, login card.
async function captureAuth(browser) {
  console.log('--- auth screens (fresh --auth-state-dir) ---');
  const stateDir = path.join(SCRATCH, 'auth-state');
  fs.mkdirSync(stateDir, { recursive: true });
  const ADMIN_USER = 'admin';
  const ADMIN_PASS = 'docs-screenshot-passphrase';

  await withApp(18192, 'sample_session.cap',
    ['--auth-mode', 'enabled', '--auth-state-dir', stateDir], 'app-auth.log', async (base) => {
    const { ctx, page } = await newPage(browser, base);
    const overlay = page.locator('.login-overlay');

    await shot('webui-auth-setup-wizard.png', async () => {
      await page.goto('/');
      await overlay.locator('input[aria-label="Admin username"]').waitFor({ timeout: 15_000 });
      await overlay.locator('input[aria-label="Admin username"]').fill(ADMIN_USER);
      await overlay.locator('input[aria-label="Password"]').fill(ADMIN_PASS);
      await overlay.locator('input[aria-label="Confirm password"]').fill(ADMIN_PASS);
      await page.waitForTimeout(300);
      await page.screenshot(png('webui-auth-setup-wizard.png'));
    });

    // Complete the wizard -> live dashboard as the new administrator.
    await overlay.locator('.login-submit').click();
    await overlay.waitFor({ state: 'hidden', timeout: 15_000 });
    await waitLiveDashboard(page);

    await shot('webui-admin-users.png', async () => {
      await page.locator('button[title="Administration"]').click();
      await page.locator('.admin-card').waitFor();
      await page.locator('.admin-tab', { hasText: 'Users' }).click();
      // Seed a second user so the list looks real.
      await page.getByRole('button', { name: 'New user' }).click();
      const panel = page.locator('.admin-panel', { hasText: 'New user' });
      await panel.locator('input[aria-label="Username"]').fill('family');
      await panel.locator('input[aria-label="Password"]').fill('family-docs-passphrase');
      await panel.locator('input[aria-label="Confirm password"]').fill('family-docs-passphrase');
      for (const ent of ['equipment.view', 'equipment.control']) {
        // Exact match: 'equipment.control' must not sweep up the whole
        // 'equipment.control.*' selector family.
        const chip = panel.locator('.ent-actions .admin-check-chip')
          .filter({ has: page.getByText(ent, { exact: true }) }).first();
        if (await chip.count()) await chip.locator('input[type="checkbox"]').check();
      }
      await panel.getByRole('button', { name: 'Create user' }).click();
      await page.locator('section[x-data="adminUsersView()"] .admin-row')
        .filter({ has: page.locator('.admin-row-title', { hasText: 'family' }) })
        .waitFor({ timeout: 10_000 });
      await page.waitForTimeout(400);
      await page.screenshot(png('webui-admin-users.png'));
    });

    await page.keyboard.press('Escape');
    await page.waitForTimeout(300);

    await shot('webui-account-menu.png', async () => {
      await page.locator('button[title="Account"]').click();
      await page.locator('.account-card').waitFor({ timeout: 5_000 });
      // The identity line must show the username, not the subject UUID.
      const identity = (await page.locator('.account-username').textContent())?.trim();
      if (identity !== ADMIN_USER) throw new Error(`account identity shows "${identity}", expected "${ADMIN_USER}"`);
      await page.waitForTimeout(400);
      await page.screenshot(png('webui-account-menu.png'));
      await page.keyboard.press('Escape');
      await page.waitForTimeout(300);
    });

    await shot('webui-panel-approval.png', async () => {
      const panel = await newPage(browser, base);
      await panel.page.goto('/');
      await panel.page.getByRole('button', { name: 'Connect a wall panel' }).click();
      const code = (await panel.page.locator('.login-pairing-code').textContent()).trim();
      await page.locator('button[title="Administration"]').click();
      await page.locator('.admin-tab', { hasText: 'Kiosk' }).click();
      const request = page.locator('#admin-panels form', { hasText: code });
      await request.waitFor({ timeout: 10_000 });
      await request.locator('input').fill('Gym panel');
      await page.waitForTimeout(300);
      await page.screenshot(png('webui-panel-approval.png'));
      await panel.ctx.close();
      await page.keyboard.press('Escape');
      await page.waitForTimeout(300);
    });

    await shot('webui-auth-login.png', async () => {
      await page.locator('button[title="Account"]').click();
      await page.locator('.account-card').waitFor({ timeout: 5_000 });
      await page.locator('.account-card').getByRole('button', { name: 'Sign out', exact: true }).click();
      await overlay.waitFor({ state: 'visible', timeout: 10_000 });
      await overlay.locator('input[aria-label="Username"]').fill(ADMIN_USER);
      await page.waitForTimeout(300);
      await page.screenshot(png('webui-auth-login.png'));
    });

    await ctx.close();
  });
}

// ---------------------------------------------------------------------------
// Guided setup — a new installation, after a successful connection test.
async function captureSetup(browser) {
  console.log('--- guided setup (no connection) ---');
  const config = path.join(SCRATCH, 'setup.conf');
  fs.writeFileSync(config, 'serial-port = /dev/aqualink-no-such-port\n');

  // Repeats a probe message of the controller, as a network adapter would deliver it.
  const adapter = net.createServer((socket) => {
    const timer = setInterval(() => socket.write(Buffer.from([0x10, 0x02, 0x40, 0x00, 0x52, 0x10, 0x03])), 20);
    socket.on('error', () => {});
    socket.on('close', () => clearInterval(timer));
  });
  await new Promise((resolve) => { adapter.listen(18195, '127.0.0.1', resolve); });

  try {
    await withApp(18194, null, ['--config', config], 'app-setup.log', async (base) => {
      const { ctx, page } = await newPage(browser, base);
      await shot('webui-setup.png', async () => {
        await page.goto('/');
        const overlay = page.locator('#setup-overlay');
        await overlay.waitFor({ timeout: 15_000 });
        await overlay.getByText('Network adapter', { exact: true }).click();
        await overlay.locator('#setup-address').fill('127.0.0.1:18195');
        await overlay.locator('#setup-transport').selectOption('raw');
        await overlay.locator('#setup-test').click();
        await overlay.locator('.setup-test-result.is-good').waitFor({ timeout: 15_000 });
        await overlay.locator('#setup-address').evaluate((el) => { el.value = '192.168.1.50:8899'; });
        await overlay.screenshot(png('webui-setup.png'));
      });
      await ctx.close();
    });
  } finally {
    adapter.close();
  }
}

// ---------------------------------------------------------------------------
// The Arzopa wall panel: its guided first setup, its setup page, and Quick Controls
// ("simple" in the code).
// No application is necessary. The setup pages come from panel/system/panel.html, with example
// answers from the panel's own service. Quick Controls is the web UI with panel/system/demo.js,
// which is the example data that the panel shows when it has no address.
// The window is 1280 x 720, because the panel shows its 1920 x 1080 screen with a zoom of 1.5.
const PANEL_SIZE = { width: 1280, height: 720 };

async function capturePanel(browser) {
  console.log('--- Arzopa wall panel (no application) ---');
  const html = path.join(ROOT, 'panel', 'system', 'panel.html');
  const state = {
    new: true, page: 'http://127.0.0.1:9004/', address: '', answers: true, problem: '', version: '', zone: '', start: 'simple', language: 'en',
    wired: { present: true, cable: true, address: '192.168.1.60' }, wifi: { present: true },
    screen: { brightness: 80, minutes: 10, rotation: 0 },
  };
  const upgrade = {
    present: '0.18.0', previous: '0.17.2', offer: '0.18.1', looked: true, phase: 'idle', percent: 0, problem: '', returned: false, tests: false, daily: true, address: '192.168.1.60',
  };
  const open = async (changes, hash = '') => {
    const { ctx, page } = await newPage(browser, 'http://panel.test', PANEL_SIZE);
    await page.route('**/*', (route) => {
      const name = new URL(route.request().url()).pathname;
      if (name === '/state') return route.fulfill({ json: { ...state, ...changes } });
      if (name.startsWith('/upgrade')) return route.fulfill({ json: name === '/upgrade' ? upgrade : {} });
      if (name.startsWith('/languages/')) return route.fulfill({ path: path.join(path.dirname(html), name) });
      if (name.startsWith('/fonts/')) return route.fulfill({ path: path.join(ROOT, 'assets', 'web', 'vendor', name) });
      return route.fulfill({ path: html, contentType: 'text/html; charset=utf-8' });
    });
    await page.goto(`/${hash}`);
    return { ctx, page };
  };
  // Go to a step of the guide. Each step has one title.
  const step = async (page, title) => {
    const heading = page.locator('#guide-title');
    await heading.filter({ hasText: /./ }).waitFor({ timeout: 10_000 });
    while (await heading.textContent() !== title) await page.locator('#guide-next').click({ timeout: 5_000 });
  };
  const address = 'http://192.168.1.10:8099';

  await shot('arzopa-panel-language.png', async () => {
    const { ctx, page } = await open({});
    await step(page, 'Select your language');
    await page.screenshot(png('arzopa-panel-language.png'));
    await ctx.close();
  });
  await shot('photo-frame-panel-setup.png', async () => {
    const { ctx, page } = await open({});
    await step(page, 'Connect the panel');
    await page.getByText('Connected', { exact: true }).waitFor({ timeout: 10_000 });
    await page.screenshot(png('photo-frame-panel-setup.png'));
    await ctx.close();
  });
  await shot('arzopa-panel-address.png', async () => {
    const { ctx, page } = await open({ zone: 'Europe/London', address });
    await step(page, 'Find Aqualink Automate');
    await page.getByText('It answers').waitFor({ timeout: 10_000 });
    await page.screenshot(png('arzopa-panel-address.png'));
    await ctx.close();
  });
  await shot('arzopa-panel-address-entry.png', async () => {
    const { ctx, page } = await open({ zone: 'Europe/London', address });
    await step(page, 'Find Aqualink Automate');
    await page.getByRole('button', { name: 'Enter the address' }).click();
    await page.locator('#schemes').waitFor({ timeout: 10_000 });
    await page.screenshot(png('arzopa-panel-address-entry.png'));
    await ctx.close();
  });
  await shot('arzopa-panel-no-answer.png', async () => {
    // The text comes from reason() in panel/system/connection.py.
    const problem = { key: 'problem.refused', place: '192.168.1.10', port: '8099' };
    const { ctx, page } = await open({ new: false, zone: 'Europe/London', address, answers: false, problem, version: '0.18.0' });
    await page.getByText('192.168.1.10 is on the network, but nothing answers on port 8099.').waitFor({ timeout: 10_000 });
    await page.screenshot(png('arzopa-panel-no-answer.png'));
    await ctx.close();
  });
  await shot('arzopa-panel-certificate.png', async () => {
    const offered = {
      name: 'Home CA', until: '31 December 2035', authority: true,
      fingerprint: Array.from({ length: 32 }, (_, i) => ((i * 37 + 0x5c) % 256).toString(16).padStart(2, '0').toUpperCase()).join(':'),
    };
    const problem = { key: 'problem.certificate_unknown' };
    const { ctx, page } = await open({ new: false, zone: 'Europe/London', address: 'https://pool.example.com', answers: false, problem, offered, version: '0.18.0' });
    await page.getByRole('button', { name: 'Look at the certificate' }).click({ timeout: 10_000 });
    await page.getByText('SHA-256 fingerprint', { exact: true }).waitFor({ timeout: 10_000 });
    await page.screenshot(png('arzopa-panel-certificate.png'));
    await ctx.close();
  });
  await shot('arzopa-panel-first-screen.png', async () => {
    const { ctx, page } = await open({ zone: 'Europe/London', address });
    await step(page, 'Choose the first screen');
    await page.screenshot({ ...png('arzopa-panel-first-screen.png'), fullPage: true });
    await ctx.close();
  });
  await shot('arzopa-panel-settings.png', async () => {
    const { ctx, page } = await open({ new: false, zone: 'Europe/London', address, version: '0.18.0' }, '#menu');
    await page.getByText('London').waitFor({ timeout: 10_000 });
    await page.screenshot({ ...png('arzopa-panel-settings.png'), fullPage: true });
    await ctx.close();
  });
  await shot('arzopa-panel-upgrade.png', async () => {
    const { ctx, page } = await open({ new: false, zone: 'Europe/London', address, version: '0.18.0', offer: '0.18.1' }, '#menu');
    await page.locator('#version').click({ timeout: 10_000 });
    await page.getByText('Install the new version').waitFor({ timeout: 10_000 });
    await page.screenshot(png('arzopa-panel-upgrade.png'));
    await ctx.close();
  });

  const web = path.join(ROOT, 'assets', 'web');
  const openDemo = async (address, onPanel = false) => {
    const { ctx, page } = await newPage(browser, 'http://demo.test', PANEL_SIZE);
    // The browser of the panel has this message handler. With it, the page shows the controls of the panel itself.
    if (onPanel) await page.addInitScript(() => { window.webkit = { messageHandlers: { panel: { postMessage() {} } } }; });
    await page.route('**/*', (route) => {
      const name = decodeURIComponent(new URL(route.request().url()).pathname).slice(1) || 'index.html';
      if (name === 'demo.js') return route.fulfill({ path: path.join(ROOT, 'panel', 'system', 'demo.js') });
      if (name === 'index.html') {
        const index = fs.readFileSync(path.join(web, name), 'utf8').replace('<script', '<script src="demo.js"></script><script');
        return route.fulfill({ body: index, contentType: 'text/html; charset=utf-8' });
      }
      const file = path.join(web, name);
      return fs.existsSync(file) ? route.fulfill({ path: file }) : route.fulfill({ status: 404 });
    });
    await page.goto(address);
    // These pictures are also for people without a panel, so remove the bar for the example data and its space.
    if (!onPanel) await page.addStyleTag({ content: '#example-data { display: none !important; } body { padding-bottom: 0 !important; } .simple-view { min-height: calc(100vh - 24px) !important; }' });
    return { ctx, page };
  };
  await shot('webui-simple-setup.png', async () => {
    const { ctx, page } = await openDemo('/?setup#simple');
    await page.locator('.simple-choice').first().waitFor({ timeout: 20_000 });
    await page.waitForTimeout(750);
    await page.screenshot({ ...png('webui-simple-setup.png'), fullPage: true });
    await ctx.close();
  });
  await shot('webui-simple.png', async () => {
    const { ctx, page } = await openDemo('/#simple');
    await page.locator('.simple-tile').first().waitFor({ timeout: 20_000 });
    await page.waitForTimeout(750);
    await page.screenshot(png('webui-simple.png'));
    await ctx.close();
  });
  await shot('webui-simple-help.png', async () => {
    const { ctx, page } = await openDemo('/#simple');
    await page.locator('.simple-tile').first().waitFor({ timeout: 20_000 });
    await page.evaluate(() => Alpine.store('alerts').handleEvent({ type: 'AlertTransition', payload: {
      condition: 'heater_fault', state: 'raised', ts: Math.floor(Date.now() / 1000), detail: '',
      params: { heaters: [{ kind: 'heater', id: '0x68', faults: ['PressureSwitch'] }] },
    } }));
    await page.locator('.simple-bar button').click({ timeout: 20_000 });
    await page.waitForTimeout(750);
    await page.screenshot(png('webui-simple-help.png'));
    await ctx.close();
  });
  await shot('arzopa-panel-example-data.png', async () => {
    const { ctx, page } = await openDemo('/#settings', true);
    const card = page.locator('#settings-wall-panel');
    await card.waitFor({ timeout: 20_000 });
    await card.evaluate((element) => element.scrollIntoView({ block: 'center' }));
    await page.waitForTimeout(750);
    await page.screenshot(png('arzopa-panel-example-data.png'));
    await ctx.close();
  });
  await shot('webui-simple-spa.png', async () => {
    const { ctx, page } = await openDemo('/#simple');
    await page.locator('.simple-card--spa .simple-main-btn:visible').first().click({ timeout: 20_000 });
    await page.locator('.simple-card--spa .simple-main-btn.is-stop:visible').waitFor({ timeout: 20_000 });
    await page.waitForTimeout(1500);
    await page.screenshot(png('webui-simple-spa.png'));
    await ctx.close();
  });
  await shot('webui-simple-settings.png', async () => {
    const { ctx, page } = await openDemo('/#settings');
    // The header of the page must not cover the top of the card.
    await page.setViewportSize({ width: PANEL_SIZE.width, height: 1000 });
    const card = page.locator('#settings-simple');
    await card.locator('.simple-choice').first().waitFor({ timeout: 20_000 });
    await page.waitForTimeout(750);
    await card.screenshot(png('webui-simple-settings.png'));
    await ctx.close();
  });
}

// ---------------------------------------------------------------------------
(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  console.log(`binary:  ${EXE}`);
  console.log(`output:  ${OUT}`);
  console.log(`scratch: ${SCRATCH}`);
  const browser = await chromium.launch();
  try {
    if (want('hero')) await captureHero(browser);
    if (want('mobile')) await captureMobile(browser);
    if (['trends', 'energy', 'schedules', 'settings', 'about', 'rtl'].some(want)) await captureAnonymous(browser);
    if (want('auth')) await captureAuth(browser);
    if (want('setup')) await captureSetup(browser);
    if (want('panel')) await capturePanel(browser);
  } finally {
    await browser.close();
  }
  console.log(failures.length ? `\nFAILURES:\n${failures.join('\n')}` : '\nAll screenshots captured.');
  process.exit(failures.length ? 1 : 0);
})();
