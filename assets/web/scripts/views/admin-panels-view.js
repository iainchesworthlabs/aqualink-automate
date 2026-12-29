/**
 * Administration — wall panels, on the Kiosk tab.
 *
 * A panel asks for a connection on its sign-in screen and shows a code. This view
 * lists the panels that wait (GET /api/pairing) while the tab is open, and sends the
 * decision (POST /api/pairing). An approved panel gets an API key with the entitlements
 * of the selected group, and it follows later changes to that group. To disconnect it,
 * revoke the key in the API keys tab.
 */
const PANELS_POLL_MS = 3000;
const PANELS_DEFAULT_GROUP = 'Wall panels';

function adminPanelsView() {
    return {
        panels: [],          // [{ code, peer_ip, name, group }]
        groups: [],          // The groups that a panel can have: [{ name, entitlements }]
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
            queueMicrotask(() => this.loadGroups().then(() => this.refresh()));
        },

        async loadGroups() {
            try {
                const resp = await fetch('/api/groups');
                if (!resp.ok) {
                    this.error = window.AquaI18n.t('admin.error_load_groups', { status: resp.status });
                    return;
                }
                // The server refuses the other groups: a panel must show the pool, and is never an administrator.
                this.groups = (await resp.json()).filter((g) => g.entitlements.includes('equipment.view')
                    && !g.entitlements.includes('system.admin'));
            } catch (_) {
                this.error = window.AquaI18n.t('admin.error_network_groups');
            }
        },

        defaultGroup() {
            return (this.groups.find((g) => g.name === PANELS_DEFAULT_GROUP) || this.groups[0] || { name: '' }).name;
        },

        entitlementsOf(name) {
            return (this.groups.find((g) => g.name === name) || { entitlements: [] }).entitlements;
        },

        describeEnt(raw) { return window.AqualinkEntitlements.describe(raw); },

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
                    || { ...r, name: window.AquaI18n.t('admin.panel_default_name'), group: this.defaultGroup() });
            } catch (_) { /* the next try can succeed */ }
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
                        ? { code: panel.code, approve, label: panel.name.trim(), target_group: panel.group }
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
