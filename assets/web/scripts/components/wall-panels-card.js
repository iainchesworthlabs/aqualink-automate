/**
 * The list of the kiosks and wall panels, in Settings and on the Kiosk tab of Administration
 * (/api/wall-panels). The markup is in the template `wall-panels-list`, which both places use.
 *
 * Each panel reports to the server. Here a person finds it, gives it a name, locks it, removes
 * it, and asks it to install the version of the app. The panel gets that request with its next
 * report, so the card loads the list again while it is open.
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
        editing: '',      // The id of the panel that gets a new name.
        newName: '',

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

        name(panel) { return panel.name || this.kind(panel); },
        kind(panel) { return window.AquaI18n.t(panel.kind === 'browser' ? 'wallpanels.browser' : 'admin.panel_default_name'); },
        seen(panel) { return window.AquaI18n.formatDateTime(Date.now() - panel.seen_seconds_ago * 1000); },
        order(panel) { return compareVersions(panel.version, this.appVersion); },
        isBusy(panel) { return panel.upgrade_waits || panel.phase !== 'idle'; },
        canUpgrade(panel) { return panel.online && !this.isBusy(panel) && this.order(panel) < 0 && panel.kind !== 'browser'; },

        badge(panel) {
            const t = window.AquaI18n.t;
            if (!panel.online) return t('wallpanels.offline');
            const order = this.order(panel);
            if (panel.kind === 'browser') return t('wallpanels.online');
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

        rename(panel) {
            this.editing = panel.id;
            this.newName = panel.name;
            this.$nextTick(() => this.$root.querySelector('.wall-panel-name input')?.focus());
        },

        async saveName(panel) {
            if (await this.send(panel, 'PATCH', { name: this.newName.trim() })) this.editing = '';
        },

        lock(panel) { return this.send(panel, 'PATCH', { locked: !panel.locked }); },

        async remove(panel) {
            const t = window.AquaI18n.t;
            if (!window.confirm(t(panel.approved ? 'wallpanels.remove_confirm_key' : 'wallpanels.remove_confirm', { name: this.name(panel) }))) return;
            await this.send(panel, 'DELETE');
        },

        async send(panel, method, body) {
            this.error = '';
            try {
                const resp = await fetch(`/api/wall-panels/${encodeURIComponent(panel.id)}`, {
                    method,
                    headers: { 'Content-Type': 'application/json' },
                    body: body && JSON.stringify(body),
                });
                if (!resp.ok) this.error = window.AquaI18n.t('wallpanels.error_change');
                await this.load();
                return resp.ok;
            } catch (_) {
                this.error = window.AquaI18n.t('wallpanels.error_change');
                return false;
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

// A browser that always shows the dashboard reports too, so that a person can find each screen.
// The software of the Linux wall panel reports itself.
const SCREEN_ID_KEY = 'aqualink_screen_id';
const SCREEN_REPORT_MS = 60000;

function screenId() {
    let id = localStorage.getItem(SCREEN_ID_KEY) || '';
    if (!/^[0-9a-f]{32}$/.test(id)) {
        id = [...crypto.getRandomValues(new Uint8Array(16))].map((byte) => byte.toString(16).padStart(2, '0')).join('');
        localStorage.setItem(SCREEN_ID_KEY, id);
    }
    return id;
}

async function reportScreen() {
    const auth = Alpine.store('auth');
    const version = Alpine.store('pool').softwareVersion;
    if (!auth.ready || !auth.isKiosk || version === '--' || window.webkit?.messageHandlers?.panel) return;
    try {
        await fetch('/api/wall-panels/report', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ id: screenId(), kind: 'browser', version, phase: 'idle', percent: 0, problem: '', handled: '' }),
        });
    } catch (_) { /* no connection or no storage: the next report can succeed */ }
}

document.addEventListener('alpine:initialized', () => {
    setTimeout(reportScreen, 5000);
    setInterval(reportScreen, SCREEN_REPORT_MS);
});
