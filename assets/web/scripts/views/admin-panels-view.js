/**
 * Administration — wall panels, on the Kiosk tab.
 *
 * A panel asks for a connection on its sign-in screen and shows a code. This view
 * lists the panels that wait (GET /api/pairing) while the tab is open, and sends the
 * decision (POST /api/pairing). An approved panel gets an API key, so to disconnect
 * it, revoke the key in the API keys tab.
 */
const PANELS_POLL_MS = 3000;

function adminPanelsView() {
    return {
        panels: [],          // [{ code, peer_ip, name, access }]
        approved: '',        // The name of the panel that was approved last.
        error: '',
        busy: false,
        timer: null,

        watch(visible) {
            clearInterval(this.timer);
            this.timer = null;
            if (!visible) { return; }
            this.timer = setInterval(() => this.refresh(), PANELS_POLL_MS);
            // Not in the effect itself, which would then depend on the data that this changes.
            queueMicrotask(() => this.refresh());
        },

        async refresh() {
            try {
                const resp = await fetch('/api/pairing');
                if (!resp.ok) {
                    this.error = window.AquaI18n.t('admin.error_load_panels', { status: resp.status });
                    return;
                }
                const { requests } = await resp.json();
                // Keep the panels that are in the list already, because a person can be typing a name.
                this.panels = requests.map((r) => this.panels.find((p) => p.code === r.code)
                    || { ...r, name: window.AquaI18n.t('admin.panel_default_name'), access: 'control' });
            } catch (_) { /* the next try can succeed */ }
        },

        entitlements(access) {
            const view = ['equipment.view', 'schedules.view', 'prefs.self'];
            if (access === 'view') { return view; }
            // `vocabulary` is the list of all the actions, from the Administration shell.
            return view.concat(this.vocabulary.filter((a) => a.startsWith('equipment.control.')).map((a) => a + ':*'));
        },

        async decide(panel, approve) {
            this.busy = true;
            this.error = '';
            this.approved = '';
            try {
                const resp = await fetch('/api/pairing', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(approve
                        ? { code: panel.code, approve, label: panel.name.trim(), entitlements: this.entitlements(panel.access) }
                        : { code: panel.code, approve }),
                });
                if (!resp.ok) { this.error = window.AquaI18n.t('admin.error_panel_decision', { status: resp.status }); }
                else if (approve) { this.approved = panel.name.trim(); }
                await this.refresh();
            } catch (_) {
                this.error = window.AquaI18n.t('auth.error_network');
            } finally {
                this.busy = false;
            }
        },
    };
}
