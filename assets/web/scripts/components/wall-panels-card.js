/**
 * Wall panels card in Settings (GET / POST /api/wall-panels).
 *
 * Each wall panel reports its version to the server. Here a person compares it with
 * the version of the app, and asks the panel to install that version. The panel gets
 * the request with its next report, so the card loads the list again while it is open.
 *
 * `watch()` is driven by an x-effect on the route.
 */
const WALL_PANELS_POLL_MS = 5000;

// Negative if `a` is older than `b`. 0.18.0-rc.9 is older than 0.18.0-rc.10, which is older than 0.18.0.
function compareVersions(a, b) {
    const split = (version) => {
        const [main, test = ''] = version.split('+')[0].split(/-(.*)/);
        return [main, test];
    };
    const [mainA, testA] = split(a);
    const [mainB, testB] = split(b);
    const order = mainA.localeCompare(mainB, 'en', { numeric: true });
    if (order || testA === testB) return order;
    if (!testA || !testB) return testA ? -1 : 1;
    return testA.localeCompare(testB, 'en', { numeric: true });
}

function wallPanelsCard() {
    return {
        panels: [],
        appVersion: '',
        asked: '',        // The id of the panel that the user asked now.
        error: '',
        timer: null,

        watch(visible) {
            clearInterval(this.timer);
            this.timer = null;
            if (!visible) return;
            this.timer = setInterval(() => this.load(), WALL_PANELS_POLL_MS);
            // Not in the effect itself, which would then depend on the data that this changes.
            queueMicrotask(() => this.load());
        },

        async load() {
            try {
                const resp = await fetch('/api/wall-panels');
                if (!resp.ok) return;
                const data = await resp.json();
                this.panels = data.panels;
                this.appVersion = data.software_version;
            } catch (_) { /* offline: keep the last list */ }
        },

        name(panel) { return panel.name || window.AquaI18n.t('admin.panel_default_name'); },
        order(panel) { return compareVersions(panel.version, this.appVersion); },
        isBusy(panel) { return panel.upgrade_waits || panel.phase !== 'idle'; },
        canUpgrade(panel) { return panel.online && !this.isBusy(panel) && this.order(panel) < 0; },

        badge(panel) {
            const t = window.AquaI18n.t;
            if (!panel.online) return t('wallpanels.offline');
            const order = this.order(panel);
            return order < 0 ? t('wallpanels.older') : order > 0 ? t('wallpanels.newer') : t('wallpanels.same');
        },

        status(panel) {
            const t = window.AquaI18n.t;
            if (!panel.online) return '';
            if (panel.upgrade_waits) return t('wallpanels.waits');
            switch (panel.phase) {
                case 'looking': return t('wallpanels.looking');
                case 'loading': return t('wallpanels.loading', { percent: panel.percent });
                case 'checking': return t('wallpanels.checking');
                case 'restarting': return t('wallpanels.restarting');
            }
            switch (panel.problem) {
                case '': return '';
                case 'no_answer': return t('wallpanels.problem_no_answer');
                case 'changed': return t('wallpanels.problem_changed');
                case 'returned': return t('wallpanels.problem_returned');
                default: return t('wallpanels.problem_failed');
            }
        },

        async upgrade(panel) {
            this.error = '';
            this.asked = panel.id;
            try {
                const resp = await fetch('/api/wall-panels', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ id: panel.id }),
                });
                if (!resp.ok) this.error = window.AquaI18n.t('wallpanels.error');
                await this.load();
            } catch (_) {
                this.error = window.AquaI18n.t('wallpanels.error');
            } finally {
                this.asked = '';
            }
        },
    };
}
