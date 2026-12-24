/**
 * Administration — Sign-in tab: how single sign-on is set up.
 *
 * Read-only over GET /api/signin-providers. The settings are startup options, because
 * they decide who is trusted, so option names are shown as they are written in the
 * configuration and are not translated.
 */
function adminSignInView() {
    return {
        loading: false,
        error: '',

        // [{ id, titleKey, enabled, options, groups, last_failure }]
        providers: [],

        async refresh() {
            this.loading = true;
            this.error = '';
            try {
                const resp = await fetch('/api/signin-providers');
                if (!resp.ok) { this.error = window.AquaI18n.t('admin.error_load_sign_in', { status: resp.status }); return; }
                const data = await resp.json();
                this.providers = [
                    { id: 'proxy', titleKey: 'admin.sign_in_proxy', ...data.proxy },
                    { id: 'oidc', titleKey: 'admin.sign_in_oidc', ...data.oidc },
                ];
            } catch (_) {
                this.error = window.AquaI18n.t('auth.error_network');
            } finally {
                this.loading = false;
            }
        },

        failureTime(failure) {
            return window.AquaI18n.formatDateTime(failure.time_unix * 1000);
        },
    };
}
