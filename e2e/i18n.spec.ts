import { test, expect, Page } from '@playwright/test';

/**
 * I18n runtime + guard-rail tests (see docs/i18n.md).
 *
 * Two jobs:
 *   1. Verify the translation machinery: lookup, placeholders, plurals,
 *      fallback, the Settings language picker, persistence, catalog parity,
 *      and the <html lang>/<html dir> contract (Arabic flips to RTL).
 *   2. Guard against regressions as features evolve:
 *      - "no missing keys" — walk every route and fail on any
 *        "[i18n] missing catalog key" console warning (a t()/$t() call whose
 *        key was never added to en.js);
 *      - "pseudo-locale scan" — switch to a runtime-generated locale whose
 *        every value is wrapped in ⟦…⟧, walk every route, and fail on visible
 *        UI text that did NOT come through the catalog (a brand-new hardcoded
 *        string that bypassed i18n entirely).
 */

const ROUTES = ['dashboard', 'detailed', 'trends', 'schedules', 'settings', 'about', 'diagnostics', 'simple'];

async function walkRoutes(page: Page) {
  for (const route of ROUTES) {
    await page.evaluate((r) => { window.location.hash = '#' + r; }, route);
    // Give Alpine a beat to render the newly-shown view (x-show templates are
    // already in the DOM; x-if templates mount on first show).
    await page.waitForTimeout(500);
  }
}

test.describe('i18n runtime', () => {
  test('lookup, placeholders, plurals and fallback behave', async ({ page }) => {
    await page.goto('/');
    const r = await page.evaluate(() => {
      const store = (window as any).Alpine.store('i18n');
      const api = (window as any).AquaI18n;
      return {
        simple: store.t('nav.dashboard'),
        placeholder: store.t('dash.set_value', { value: '28 °C' }),
        pluralOne: store.tn('sched.conflicts', 1),
        pluralOther: store.tn('sched.conflicts', 3),
        fallbackReturnsKey: store.t('definitely.not_a_key'),
        bridgeMatchesStore: api.t('nav.dashboard') === store.t('nav.dashboard'),
        locales: store.locales.map((l: any) => l.code),
      };
    });
    expect(r.simple).toBe('Dashboard');
    expect(r.placeholder).toBe('Set 28 °C');
    expect(r.pluralOne).toBe('1 schedule conflicts with a controller program');
    expect(r.pluralOther).toBe('3 schedules conflict with a controller program');
    expect(r.fallbackReturnsKey).toBe('definitely.not_a_key');
    expect(r.bridgeMatchesStore).toBe(true);
    expect(r.locales).toEqual(expect.arrayContaining(['en', 'de', 'es', 'fr', 'ar', 'he', 'ja', 'zh']));
  });

  test('defaults to English with LTR document attributes', async ({ page }) => {
    await page.goto('/');
    await expect(page.locator('html')).toHaveAttribute('lang', 'en');
    await expect(page.locator('html')).toHaveAttribute('dir', 'ltr');
    await expect(page.locator('.nav-link').first()).toHaveText('Dashboard');
  });

  test('language picker switches to German, persists, and survives reload', async ({ page }) => {
    await page.goto('/#settings');
    // The picker lives in Settings → Appearance; switching re-renders every binding.
    await page.locator('.settings-card select.settings-input').first().selectOption('de');
    // A live switch loads the catalog asynchronously — wait for it to register
    // before reading it (the swap into the DOM is reactive and follows).
    await page.waitForFunction(() => !!(window as any).AquaI18n.catalogs.de);
    const deDashboard = await page.evaluate(() => (window as any).AquaI18n.catalogs.de['nav.dashboard']);
    await expect(page.locator('.nav-link').first()).toHaveText(deDashboard);
    await expect(page.locator('html')).toHaveAttribute('lang', 'de');
    expect(await page.evaluate(() => localStorage.getItem('locale'))).toBe('de');

    await page.reload();
    await expect(page.locator('html')).toHaveAttribute('lang', 'de');
    await expect(page.locator('.nav-link').first()).toHaveText(deDashboard);

    // The saved locale's catalog must load SYNCHRONOUSLY at boot (parser-
    // inserted via document.write), not via async injection — async loading
    // renders an English first paint and freezes boot-time toasts in English.
    // A parser-inserted script has async === false; a dynamically created one
    // defaults to async === true.
    const syncLoaded = await page.evaluate(() => {
      const s = document.querySelector('script[src^="/i18n/de.js"]') as HTMLScriptElement | null;
      return s ? s.async === false : false;
    });
    expect(syncLoaded, 'saved locale catalog must be parser-loaded at boot (no English flash)').toBe(true);

    // Restore English so later tests start clean.
    await page.evaluate(async () => { await (window as any).Alpine.store('i18n').setLocale('en'); localStorage.removeItem('locale'); });
  });

  test('Arabic flips the document to RTL and back', async ({ page }) => {
    await page.goto('/');
    await page.evaluate(async () => { await (window as any).Alpine.store('i18n').setLocale('ar'); });
    await expect(page.locator('html')).toHaveAttribute('dir', 'rtl');
    await expect(page.locator('html')).toHaveAttribute('lang', 'ar');
    await page.evaluate(async () => { await (window as any).Alpine.store('i18n').setLocale('en'); localStorage.removeItem('locale'); });
    await expect(page.locator('html')).toHaveAttribute('dir', 'ltr');
  });

  test('Hebrew is RTL and the vendored Hebrew face serves its glyphs (Phase 5)', async ({ page }) => {
    await page.goto('/');
    const r = await page.evaluate(async () => {
      const store = (window as any).Alpine.store('i18n');
      await store.setLocale('he');
      const dir = document.documentElement.dir;
      await document.fonts.load("16px 'Noto Sans Hebrew'", 'לוח בקרה');
      await document.fonts.ready;
      const loaded = [...document.fonts].some(
        (f) => f.family.replace(/['"]/g, '') === 'Noto Sans Hebrew' && f.status === 'loaded');
      const check = document.fonts.check("16px 'Noto Sans Hebrew'", 'לוח');
      await store.setLocale('en');
      localStorage.removeItem('locale');
      return { dir, loaded, check };
    });
    expect(r.dir).toBe('rtl');
    expect(r.loaded).toBe(true);
    expect(r.check).toBe(true);
  });

  test('Chinese applies its named system font stack (Phase 5)', async ({ page }) => {
    await page.goto('/');
    const r = await page.evaluate(async () => {
      const store = (window as any).Alpine.store('i18n');
      await store.setLocale('zh');
      const stack = getComputedStyle(document.documentElement).getPropertyValue('--font-ui');
      const lang = document.documentElement.lang;
      await store.setLocale('en');
      localStorage.removeItem('locale');
      return { stack, lang };
    });
    expect(r.lang).toBe('zh');
    expect(r.stack).toContain('PingFang SC');
    expect(r.stack).toContain('Microsoft YaHei');
  });

  test('RTL actually mirrors the layout (Phase 3 logical-properties pass)', async ({ page }) => {
    await page.goto('/');
    const r = await page.evaluate(async () => {
      const store = (window as any).Alpine.store('i18n');

      const probe = () => {
        const brand = document.querySelector('.nav-brand')!.getBoundingClientRect();
        const toast = document.querySelector('.toast-container')!.getBoundingClientRect();
        return { brandX: brand.x, toastX: toast.x, mid: window.innerWidth / 2 };
      };

      const ltr = probe();
      await store.setLocale('ar');
      await new Promise((res) => setTimeout(res, 300));
      const rtl = probe();

      // Time-axis geometry stays physical LTR even under dir=rtl.
      document.location.hash = '#diagnostics';
      await new Promise((res) => setTimeout(res, 500));
      const chart = document.querySelector('.bw-chart');
      const chartDirection = chart ? getComputedStyle(chart).direction : 'missing';

      await store.setLocale('en');
      localStorage.removeItem('locale');
      return { ltr, rtl, chartDirection };
    });

    // Brand: left side in LTR, right side in RTL.
    expect(r.ltr.brandX).toBeLessThan(r.ltr.mid);
    expect(r.rtl.brandX).toBeGreaterThan(r.rtl.mid);
    // Toasts: inline-end corner — right half in LTR, left half in RTL.
    expect(r.ltr.toastX).toBeGreaterThan(r.ltr.mid);
    expect(r.rtl.toastX).toBeLessThan(r.rtl.mid);
    // Chart geometry is direction-pinned.
    expect(r.chartDirection).toBe('ltr');
  });

  test('the vendored Arabic face serves Arabic glyphs (Phase 4)', async ({ page }) => {
    await page.goto('/');
    const r = await page.evaluate(async () => {
      const store = (window as any).Alpine.store('i18n');
      await store.setLocale('ar');
      await document.fonts.load("16px 'Noto Sans Arabic'", 'لوحة التحكم');
      await document.fonts.ready;
      const loaded = [...document.fonts].some(
        (f) => f.family.replace(/['"]/g, '') === 'Noto Sans Arabic' && f.status === 'loaded');
      const check = document.fonts.check("16px 'Noto Sans Arabic'", 'لوحة');
      const stack = getComputedStyle(document.documentElement).getPropertyValue('--font-ui');
      await store.setLocale('en');
      localStorage.removeItem('locale');
      return { loaded, check, hasArabicInStack: stack.includes('Noto Sans Arabic') };
    });
    expect(r.loaded).toBe(true);
    expect(r.check).toBe(true);
    expect(r.hasArabicInStack).toBe(true);
  });

  test('every shipped locale has full key parity with English', async ({ page }) => {
    await page.goto('/');
    const result = await page.evaluate(async () => {
      const store = (window as any).Alpine.store('i18n');
      const api = (window as any).AquaI18n;
      const problems: string[] = [];
      const enKeys = Object.keys(api.catalogs.en);
      for (const loc of store.locales) {
        if (loc.code === 'en') continue;
        await store.setLocale(loc.code); // loads the catalog on demand
        const cat = api.catalogs[loc.code];
        if (!cat) { problems.push(`${loc.code}: catalog failed to load`); continue; }
        const keys = new Set(Object.keys(cat));
        for (const k of enKeys) if (!keys.has(k)) problems.push(`${loc.code}: missing ${k}`);
        for (const k of keys) if (!enKeys.includes(k)) problems.push(`${loc.code}: extra ${k}`);
      }
      await store.setLocale('en');
      localStorage.removeItem('locale');
      return problems;
    });
    expect(result).toEqual([]);
  });
});

test.describe('locale-aware value formatting (Phase 1)', () => {
  test('formatting helpers follow the active locale, including pinned Arabic digits', async ({ page }) => {
    await page.goto('/');
    const r = await page.evaluate(async () => {
      const api = (window as any).AquaI18n;
      const store = (window as any).Alpine.store('i18n');
      const en = {
        number: api.formatNumber(1234.5, { maximumFractionDigits: 1 }),
        tempC: api.formatTemperature({ celsius: 28, fahrenheit: 82.4 }, 'Celsius'),
        tempF: api.formatTemperature({ celsius: 28, fahrenheit: 82.4 }, 'Fahrenheit'),
        placeholder: api.formatTemperature('--', 'Celsius'),
      };
      await store.setLocale('ar');
      const ar = { number: api.formatNumber(30) };
      await store.setLocale('en');
      localStorage.removeItem('locale');
      return { en, ar };
    });
    expect(r.en.number).toBe('1,234.5');
    expect(r.en.tempC).toContain('28');
    expect(r.en.tempC).toContain('°C');
    expect(r.en.tempF).toContain('82.4');
    expect(r.en.tempF).toContain('°F');
    expect(r.en.placeholder).toBe('--');
    expect(r.ar.number).toBe('٣٠'); // Eastern Arabic-Indic digits (registry numberLocale pin)
  });

  test('the temperature display-units preference flows from the server to the UI', async ({ page, request }) => {
    const put = await request.put('/api/preferences', { data: { temperature_units: 'Fahrenheit' } });
    expect(put.ok()).toBeTruthy();
    try {
      await page.goto('/');
      // fetchInitial loads the preference asynchronously with the equipment data.
      await page.waitForFunction(() => (window as any).Alpine.store('pool').displayUnits === 'Fahrenheit');
      const formatted = await page.evaluate(() =>
        (window as any).Alpine.store('pool')._displayTemp({ celsius: 28, fahrenheit: 82.4 }));
      expect(formatted).toContain('°F');
    } finally {
      // Restore for the rest of the suite (the backend keeps prefs in memory).
      await request.put('/api/preferences', { data: { temperature_units: 'Celsius' } });
    }
  });
});

test.describe('structured API errors (Phase 2)', () => {
  test('error responses carry a stable code + params next to the English message', async ({ request }) => {
    // Setpoint validation: code + interpolation params.
    const bad = await request.post('/api/equipment/setpoints', { data: { pool: 'abc' } });
    expect(bad.status()).toBe(400);
    const body = await bad.json();
    expect(body.code).toBe('setpoint_not_a_number');
    expect(body.error).toContain('must be a number');
    expect(body.params?.target).toBe('pool');

    // Preferences validation: code plumbed through PreferencesService.
    const prefs = await request.put('/api/preferences', { data: { temperature_units: 'Kelvin' } });
    expect(prefs.status()).toBe(400);
    const prefsBody = await prefs.json();
    expect(prefsBody.code).toBe('invalid_temperature_units');
    expect(prefsBody.error).toContain('Celsius');

    // Recording control: invalid action.
    const rec = await request.post('/api/diagnostics/recording', { data: { action: 'pause' } });
    expect([400, 503]).toContain(rec.status());
    expect((await rec.json()).code).toMatch(/^recording_/);
  });

  test('the UI translates error codes through the catalog', async ({ page }) => {
    await page.goto('/');
    const r = await page.evaluate(async () => {
      const api = (window as any).AquaI18n;
      const store = (window as any).Alpine.store('i18n');
      const en = api.apiError({ error: 'Invalid severity level', code: 'invalid_severity' }, 'fallback');
      await store.setLocale('ja');
      const ja = api.apiError({ error: 'Invalid severity level', code: 'invalid_severity' }, 'fallback');
      const unknownCode = api.apiError({ error: 'Wire English', code: 'not_a_real_code' }, 'fallback');
      await store.setLocale('en');
      localStorage.removeItem('locale');
      return { en, ja, unknownCode };
    });
    expect(r.en).toBe('Invalid severity level.');
    expect(r.ja).toBe('無効なログレベルです。');
    expect(r.unknownCode).toBe('Wire English'); // unknown code falls back to the server message
  });
});

test.describe('i18n guard rails', () => {
  test('no missing catalog keys anywhere in the UI', async ({ page }) => {
    const missing: string[] = [];
    page.on('console', (msg) => {
      if (msg.text().includes('[i18n] missing catalog key')) missing.push(msg.text());
    });
    await page.goto('/');
    await walkRoutes(page);
    // Open the diagnostics modals too — their templates mount on demand.
    await page.evaluate(() => { window.location.hash = '#diagnostics'; });
    await page.waitForTimeout(500);
    const logBtn = page.locator('.log-configure-btn');
    if (await logBtn.isEnabled().catch(() => false)) {
      await logBtn.click();
      await page.waitForTimeout(300);
      await page.keyboard.press('Escape');
    }
    expect(missing).toEqual([]);
  });

  test('pseudo-locale scan: all visible UI text comes through the catalog', async ({ page }) => {
    await page.goto('/');

    // Register a runtime pseudo-locale: every English value wrapped in ⟦…⟧.
    await page.evaluate(async () => {
      const api = (window as any).AquaI18n;
      const xx: Record<string, string> = {};
      for (const [k, v] of Object.entries(api.catalogs.en)) xx[k] = '⟦' + v + '⟧';
      api.catalogs.xx = xx;
      api.SUPPORTED_LOCALES.push({ code: 'xx', name: 'Pseudo', dir: 'ltr' });
      await (window as any).Alpine.store('i18n').setLocale('xx');
    });

    await walkRoutes(page);

    const offenders = await page.evaluate(() => {
      // Elements whose text legitimately does NOT come from the catalog:
      // server/device-originated data, technical tokens, and the brand.
      const EXEMPT_SELECTOR = [
        'code', 'pre', 'script', 'style', 'option',
        '[data-i18n-exempt]',
        '.nav-brand', '.login-title',                       // brand
        '.heater-label', '.eq-control-label', '.other-equip-label', // device labels (API)
        '.settings-name-field',                             // Device Names card: canonical device labels
        '.sched-name', '.sched-trk-label', '.sched-meta',   // schedule/device names + summaries incl. targets
        '.sched-conflict-item', '.sched-row-conflict-msg',  // embed device names
        '.dmc-name', '.dmc-addr', '.dmc-summary', '.diag-modal-summary', // device diagnostics data
        '.diag-screen', '.diag-raw', '.diag-cmd-desc', '.diag-cmd-outcome',
        '.mstat-type', '.log-chan-name', '.logsum-chip', '.log-seg-btn', // wire tokens (message types, channels, severities)
        '.logsum-global-val', '.badge', '.mqtt-val', '.kv-v', '.health-kv :last-child',
        '.matter-kv :last-child', '.spaside-key-fn', '.prof-backend-btn', '.prof-state',
        '.accent-swatch-name',                              // theme names (client config values)
        '.trends-chip', '.trends-stat-label', '.trends-readout',
        '.rec-capture-name', '.rec-capture-meta',           // capture filenames + sizes (server data)
        '.health-endpoint', '.sched-empty-pill', '.trends-empty-pill', // endpoint literals
        '.info-grid dd',                                    // About values (server version data / brand fallback)
        '.trends-error',                                    // snapshot error string (translated at assignment time)
        '.sched-bar', '.sched-mk',                          // timeline hover titles embed schedule/device names
        '.accent-swatch',                                   // aria-label carries the theme name (client config value)
      ].join(',');
      // Token shapes that are legitimately untranslated wherever they appear.
      const TOKEN_RE = /^(?:[-–—·.,:;()%°#'"\/\\+\d\s]|GET|POST|PUT|HTTP|API|MQTT|TLS|SWG|ORP|pH|ppm|mV|µs|ms|kB|KB|MB|GB|B|P\d+|v\d[\w.]*|0x[0-9a-fA-F]+|--|…)+$/;

      const bad = new Set<string>();
      const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
      let node: Node | null;
      while ((node = walker.nextNode())) {
        const text = (node.textContent || '').trim();
        // Either bracket proves catalog origin: an x-html value with inner
        // <code> tags splits into text nodes that carry only one of the pair.
        if (!text || text.includes('⟦') || text.includes('⟧')) continue;
        if (!/[A-Za-z]{3,}/.test(text)) continue;               // numbers / punctuation / short tokens
        if (TOKEN_RE.test(text)) continue;
        const el = node.parentElement;
        if (!el) continue;
        const style = window.getComputedStyle(el);
        if (style.display === 'none' || style.visibility === 'hidden') continue;
        if (el.closest(EXEMPT_SELECTOR)) continue;
        if (el.closest('[x-cloak]')) continue;                  // never shown in this state
        // Inner elements of an x-html binding (e.g. an <a> or <strong> inside
        // a translated sentence) split the value into marker-less leaf text
        // nodes. If the holder's full text carries BOTH pseudo-brackets, the
        // whole value came from the catalog by construction — x-html replaces
        // the holder's content entirely, so nothing inside can be hardcoded.
        const holder = el.closest('[x-html]');
        if (holder) {
          const ht = holder.textContent || '';
          if (ht.includes('⟦') && ht.includes('⟧')) continue;
        }
        bad.add(`${el.tagName.toLowerCase()}.${el.className}: "${text.slice(0, 80)}"`);
      }

      // Attribute pass: tooltips, placeholders and screen-reader labels are
      // user-visible too but never appear as text nodes. Hidden elements are
      // deliberately NOT skipped — a static attribute is authored markup, and
      // posture-gated affordances (e.g. the guest lock hints) must come from
      // the catalog even when this run's auth posture never displays them.
      const ATTRS = ['title', 'placeholder', 'aria-label', 'alt'];
      // Attribute values that are legitimately untranslated: URLs and
      // example filenames (input placeholders showing a literal file name).
      const ATTR_SHAPE_RE = /^(?:https?:\/\/\S+|[\w-]+\.[a-z0-9]{2,5})$/i;
      for (const el of Array.from(document.body.querySelectorAll('[title],[placeholder],[aria-label],[alt]'))) {
        if (el.closest(EXEMPT_SELECTOR) || el.closest('[x-cloak]')) continue;
        for (const attr of ATTRS) {
          const v = (el.getAttribute(attr) || '').trim();
          // As with text nodes, either pseudo-bracket proves catalog origin.
          if (!v || v.includes('⟦') || v.includes('⟧')) continue;
          if (!/[A-Za-z]{3,}/.test(v)) continue;
          if (TOKEN_RE.test(v) || ATTR_SHAPE_RE.test(v)) continue;
          bad.add(`${el.tagName.toLowerCase()}.${el.className}[${attr}]: "${v.slice(0, 80)}"`);
        }
      }
      return [...bad].sort();
    });

    expect(offenders, 'visible text that bypassed the i18n catalog — add it to en.js (and every locale) or mark the element data-i18n-exempt if it is server/device data').toEqual([]);

    // Clean up.
    await page.evaluate(async () => {
      await (window as any).Alpine.store('i18n').setLocale('en');
      localStorage.removeItem('locale');
    });
  });
});
