import { test, expect, Page } from '@playwright/test';

/**
 * E2E — UI authentication (Wave A: identity system, username/password sessions).
 *
 * Runs ONLY when playwright.config.ts is invoked with AQUALINK_AUTH_MODE=enabled,
 * which boots the real binary with:
 *
 *   --auth-mode enabled --auth-state-dir <fresh temp dir>
 *
 * The fresh state dir means the user store starts EMPTY, so `/api/auth/me`
 * reports `setup_required: true` and the SPA shows the first-run setup wizard.
 * These tests run SERIALLY against ONE server instance (workers: 1,
 * fullyParallel: false), so the admin created by the first test persists on disk
 * for the login/session tests that follow. Test order below is therefore
 * significant and enforced with test.describe.serial.
 *
 * What this covers (the Wave A acceptance list):
 *   1. first-run setup wizard -> logged in;
 *   2. logout -> login card;
 *   3. wrong password shows the one indistinguishable error;
 *   4. password change (min-12, confirm);
 *   5. session list + revoke.
 *
 * The credentials are created by test 1 and reused by the later tests.
 */

const ADMIN_USER = 'e2eadmin';
const ADMIN_PASS = 'correct-horse-battery-staple'; // >= 12 chars
const NEW_PASS = 'even-longer-passphrase-2026';     // >= 12 chars

// The chemistry section proves the authenticated /ws/equipment socket delivered
// live replay data — i.e. the WS bearer-subprotocol path works end to end.
async function expectLiveDashboard(page: Page) {
  await expect(page.locator('.login-overlay')).toBeHidden();
  await expect(page.locator('.section-title', { hasText: 'Water Chemistry' })).toBeVisible();
  const saltCard = page
    .locator('.gauge-card')
    .filter({ has: page.locator('.gauge-label', { hasText: 'Salt' }) });
  // The chem dial renders through the i18n number formatter (Intl.NumberFormat),
  // which groups thousands per locale — "3,200" in en — so tolerate an optional
  // grouping separator (comma / dot / space / nbsp / narrow-nbsp).
  await expect(saltCard.locator('.chem-dial-num')).toHaveText(/3[\s,.]?200/, { timeout: 15_000 });
}

async function loginViaCard(page: Page, user: string, pass: string, remember = false) {
  const overlay = page.locator('.login-overlay');
  await overlay.locator('input[aria-label="Username"]').fill(user);
  await overlay.locator('input[aria-label="Password"]').fill(pass);
  if (remember) {
    await overlay.locator('.login-remember input').check();
  }
  await overlay.locator('.login-submit').click();
}

test.describe.serial('UI authentication (identity system)', () => {
  // page.route() cannot see requests that pass through the service worker.
  test.use({ serviceWorkers: 'block' });

  test('first-run setup wizard creates the admin and lands on the live dashboard', async ({ page }) => {
    // Guard: no protected endpoint should be fetched (and 401) before the
    // session is ready. Eager view init() calls that fire pre-login are the
    // classic source of first-paint 401 console noise — the settings view now
    // defers its load until auth:ready.
    const unauthorized: string[] = [];
    page.on('response', (r) => {
      if (r.status() === 401 && /\/api\/(preferences|diagnostics\/(matter|profiling))/.test(r.url())) {
        unauthorized.push(`${r.status()} ${new URL(r.url()).pathname}`);
      }
    });

    await page.goto('/');

    // Empty user store -> the setup wizard is shown (not the login card): it asks
    // for a username plus password + confirm.
    const overlay = page.locator('.login-overlay');
    await expect(overlay).toBeVisible();
    await expect(overlay.locator('input[aria-label="Admin username"]')).toBeVisible();

    const pw = overlay.locator('input[aria-label="Password"]');
    const confirm = overlay.locator('input[aria-label="Confirm password"]');

    // Too-short password keeps the submit disabled and shows the min-length hint.
    await overlay.locator('input[aria-label="Admin username"]').fill(ADMIN_USER);
    await pw.fill('short');
    await confirm.fill('short');
    await expect(overlay.locator('.login-submit')).toBeDisabled();

    // A valid, matching, >=12-char password enables submit.
    await pw.fill(ADMIN_PASS);
    await confirm.fill(ADMIN_PASS);
    await expect(overlay.locator('.login-submit')).toBeEnabled();
    await overlay.locator('.login-submit').click();

    // Setup auto-logs-in -> overlay hides, the live dashboard renders.
    await expectLiveDashboard(page);

    // No protected endpoint was fetched before the session was ready (the
    // post-login fetches carry the token and return 200, so any 401 here means
    // a view fetched too early).
    expect(unauthorized, `unexpected pre-auth 401s: ${unauthorized.join(', ')}`).toHaveLength(0);
  });

  test('wrong password shows the indistinguishable error; correct password signs in', async ({ page }) => {
    await page.goto('/');
    const overlay = page.locator('.login-overlay');

    // Accounts now exist -> the login card (not the setup wizard) is shown.
    await expect(overlay).toBeVisible();
    await expect(overlay.locator('input[aria-label="Username"]')).toBeVisible();

    // Wrong password -> the single generic error, still on the login card.
    await loginViaCard(page, ADMIN_USER, 'this-is-the-wrong-password');
    await expect(overlay.locator('.login-error')).toBeVisible();
    await expect(overlay).toBeVisible();

    // Correct password (remember me) -> live dashboard.
    await loginViaCard(page, ADMIN_USER, ADMIN_PASS, true);
    await expectLiveDashboard(page);

    // "Remember me" persisted the refresh token: a reload stays signed in.
    await page.reload();
    await expectLiveDashboard(page);
  });

  test('logout returns to the login card; logging back in works', async ({ page }) => {
    await page.goto('/');
    await loginViaCard(page, ADMIN_USER, ADMIN_PASS, true);
    await expectLiveDashboard(page);

    // Open the account menu.
    await page.locator('button[title="Account"]').click();

    // Regression: the identity line used to render the raw user UUID because
    // GET /api/auth/me carried no human-readable name — it must show the
    // username the admin was created with.
    await expect(page.locator('.account-card .account-username')).toHaveText(ADMIN_USER);

    // Sign out.
    await page.locator('.account-card').getByRole('button', { name: 'Sign out', exact: true }).click();

    // Back to the login card.
    await expect(page.locator('.login-overlay')).toBeVisible();
    await expect(page.locator('.login-overlay input[aria-label="Username"]')).toBeVisible();

    // Log back in.
    await loginViaCard(page, ADMIN_USER, ADMIN_PASS);
    await expectLiveDashboard(page);
  });

  test('account menu lists this session and can revoke another', async ({ page }) => {
    // Open a first session (remember me so the refresh token survives).
    await page.goto('/');
    await loginViaCard(page, ADMIN_USER, ADMIN_PASS, true);
    await expectLiveDashboard(page);

    // Open a SECOND, independent browser session for the same user so there are
    // at least two sessions to see and revoke.
    const second = await page.context().browser()!.newContext();
    const secondPage = await second.newPage();
    await secondPage.goto('/');
    await loginViaCard(secondPage, ADMIN_USER, ADMIN_PASS);
    await expectLiveDashboard(secondPage);

    // Back on the first page, open the account menu and read the session list.
    await page.locator('button[title="Account"]').click();
    const card = page.locator('.account-card');
    await expect(card).toBeVisible();
    const sessions = card.locator('.account-session');
    await expect(sessions.first()).toBeVisible();
    const before = await sessions.count();
    expect(before).toBeGreaterThanOrEqual(2);

    // Revoke one; the row count drops.
    await sessions.first().locator('.account-revoke').click();
    await expect(sessions).toHaveCount(before - 1);

    await second.close();
  });

  test('a refresh that cannot be completed keeps the session; a refused one ends it', async ({ page }) => {
    await page.goto('/');
    await loginViaCard(page, ADMIN_USER, ADMIN_PASS, true);
    await expectLiveDashboard(page);

    const storedRefresh = () => page.evaluate(() => localStorage.getItem('aqualink_refresh'));
    const callApi = () => page.evaluate(() => fetch('/api/equipment').then((resp) => resp.status));

    // Every /api/equipment call now looks like an expired access token.
    await page.route('**/api/equipment', (route) => route.fulfill({ status: 401 }));

    // Server busy, then unreachable: still signed in, "remember me" intact.
    await page.route('**/api/auth/refresh', (route) => route.fulfill({ status: 503 }));
    expect(await callApi()).toBe(401);
    expect(await storedRefresh()).toBeTruthy();

    await page.unroute('**/api/auth/refresh');
    await page.route('**/api/auth/refresh', (route) => route.abort());
    expect(await callApi()).toBe(401);
    expect(await storedRefresh()).toBeTruthy();
    expect(await page.evaluate(() => localStorage.getItem('aqualink_remember'))).toBe('1');
    await expect(page.locator('.login-overlay')).toBeHidden();

    // The server refuses the refresh token: the session is over.
    await page.unroute('**/api/auth/refresh');
    await page.route('**/api/auth/refresh', (route) => route.fulfill({ status: 401 }));
    expect(await callApi()).toBe(401);
    await expect(page.locator('.login-overlay')).toBeVisible();
    expect(await storedRefresh()).toBeNull();
  });

  test('"remember me" survives a browser restart', async ({ page }) => {
    await page.goto('/');
    await loginViaCard(page, ADMIN_USER, ADMIN_PASS, true);
    await expectLiveDashboard(page);

    // A restart drops sessionStorage (the access token) and keeps localStorage.
    await page.evaluate(() => sessionStorage.clear());
    await page.reload();
    await expectLiveDashboard(page);
  });

  test('a trusted proxy signs the user in, and signing out is respected', async ({ page }) => {
    await page.setExtraHTTPHeaders({ 'Remote-User': 'proxy-pat', 'Remote-Groups': 'family,pool-admins' });

    // No sign-in card: the proxy vouches for the visitor.
    await page.goto('/');
    await expectLiveDashboard(page);

    // The provider holds the password, so there is none to change here.
    await page.locator('button[title="Account"]').click();
    const card = page.locator('.account-card');
    await expect(card.locator('.account-username')).toHaveText('proxy-pat');
    await expect(card.getByText('Change password')).toBeHidden();

    // Signing out must not sign the user straight back in, even after a reload.
    await card.getByRole('button', { name: 'Sign out', exact: true }).click();
    const overlay = page.locator('.login-overlay');
    await expect(overlay).toBeVisible();
    await page.reload();
    await expect(overlay).toBeVisible();

    await overlay.getByRole('button', { name: 'Sign in with single sign-on' }).click();
    await expectLiveDashboard(page);

    // The administrator's view of the account.
    await page.locator('button[title="Administration"]').click();
    const row = page.locator('.admin-row', { hasText: 'proxy-pat' });
    await expect(row.locator('.admin-badge', { hasText: 'Single sign-on' })).toBeVisible();
    await expect(row.locator('.account-group-chip', { hasText: 'Administrators' })).toBeVisible();
    await expect(row.getByRole('button', { name: 'Password' })).toBeHidden();
  });

  test('signing in at an OpenID Connect provider opens a session', async ({ page }) => {
    await page.goto('/');
    const overlay = page.locator('.login-overlay');
    await overlay.getByRole('button', { name: 'Sign in with single sign-on' }).click();

    // To the provider and back, with the code taken out of the address.
    await expectLiveDashboard(page);
    expect(new URL(page.url()).search).toBe('');
    await page.locator('button[title="Account"]').click();
    await expect(page.locator('.account-card .account-username')).toHaveText('oidc-olga');
    await page.locator('.account-card .account-close').click();

    // The administrator sees the setup, and that one mapped group is missing.
    await page.locator('button[title="Administration"]').click();
    await page.getByRole('tab', { name: 'Sign-in' }).click();
    const panel = page.locator('.admin-panel', { hasText: 'OpenID Connect' });
    await expect(panel.getByText('oidc-issuer')).toBeVisible();
    await expect(panel.locator('li', { hasText: 'Household' }).getByText('Group does not exist')).toBeVisible();
    await expect(panel.locator('li', { hasText: 'pool-admins' }).getByText('Group does not exist')).toBeHidden();
  });

  test('a sign-in this tab did not start is refused', async ({ page }) => {
    const finishes: string[] = [];
    page.on('request', (request) => { if (request.url().includes('/oidc/finish')) finishes.push(request.url()); });

    await page.goto('/?code=stolen&state=forged');
    const overlay = page.locator('.login-overlay');
    await expect(overlay.locator('.login-error')).toHaveText('Sign-in failed. Please try again.');
    expect(new URL(page.url()).search).toBe('');
    expect(finishes).toHaveLength(0);
  });

  test('password change requires min-12 + confirm and reflects the session cull', async ({ page }) => {
    await page.goto('/');
    await loginViaCard(page, ADMIN_USER, ADMIN_PASS, true);
    await expectLiveDashboard(page);

    await page.locator('button[title="Account"]').click();
    const card = page.locator('.account-card');
    // Scope to the change-password section: the account card has other
    // .login-error spans (e.g. the sessions section), so an unscoped locator
    // would match more than one element under Playwright strict mode.
    const pwSection = card.locator('.account-section', { hasText: 'Change password' });
    const newPw = pwSection.locator('input[aria-label="New password"]');
    const confirmPw = pwSection.locator('input[aria-label="Confirm new password"]');

    // Too short -> client-side error, no request.
    await newPw.fill('short');
    await confirmPw.fill('short');
    await pwSection.getByRole('button', { name: /Update password/ }).click();
    await expect(pwSection.locator('.login-error')).toBeVisible();

    // Mismatch -> error.
    await newPw.fill(NEW_PASS);
    await confirmPw.fill(NEW_PASS + 'x');
    await pwSection.getByRole('button', { name: /Update password/ }).click();
    await expect(pwSection.locator('.login-error')).toBeVisible();

    // Valid + matching -> success; the "other sessions signed out" note appears.
    await newPw.fill(NEW_PASS);
    await confirmPw.fill(NEW_PASS);
    await card.getByRole('button', { name: /Update password/ }).click();
    await expect(card.locator('.account-ok')).toBeVisible();

    // The new password now works for a fresh login; restore the original so the
    // serial suite's later reruns (if any) remain deterministic is unnecessary —
    // this is the last test — but prove the change took effect.
    await card.getByRole('button', { name: 'Sign out', exact: true }).click();
    await expect(page.locator('.login-overlay')).toBeVisible();
    await loginViaCard(page, ADMIN_USER, NEW_PASS);
    await expectLiveDashboard(page);
  });
});
