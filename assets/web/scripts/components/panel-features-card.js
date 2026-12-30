/**
 * Panel features card in Settings (GET / PUT /api/panel-features).
 *
 * Not all panels have the same functions. With "Automatic", the server uses a
 * feature if the revision of the panel has it, and if it does not disturb a real
 * iAqualink. A person can also turn a feature on in these cases, but must first
 * accept the risk. The changes apply after a restart of the app.
 *
 * `onShown()` is driven by an x-effect on the route.
 */

// These use the fast touch panel, so they are off without it.
const FEATURES_OF_THE_TOUCH_PANEL = ['direct_setpoints', 'direct_switching', 'change_notices', 'direct_lights'];

function panelFeaturesCard() {
    return {
        state: null,      // last /api/panel-features body
        choices: {},      // feature id -> value that the user picked and did not save yet
        accepted: false,
        saving: false,
        saved: false,
        error: '',

        onShown() { this.load(); },

        async load() {
            try {
                const resp = await fetch('/api/panel-features');
                if (resp.ok) this.state = await resp.json();
            } catch (_) { /* offline: keep the last state */ }
        },

        get visible() { return !!this.state && !this.state.change_blocked; },
        get features() { return this.state ? this.state.features : []; },

        get revisionText() {
            if (!this.state) return '';
            return this.state.revision
                ? window.AquaI18n.t('panel_features.revision', { revision: this.state.revision })
                : window.AquaI18n.t('panel_features.revision_unknown');
        },

        chosen(feature) { return this.choices[feature.id] ?? feature.selected; },
        choose(feature, value) {
            this.saved = false;
            this.accepted = false;
            if (value === feature.selected) delete this.choices[feature.id];
            else this.choices[feature.id] = value;
        },

        get touchPanelOff() {
            const touchPanel = this.features.find((feature) => feature.id === 'fast_touch_panel');
            return !!touchPanel && this.chosen(touchPanel) === 'off';
        },
        needsTouchPanel(feature) { return this.touchPanelOff && FEATURES_OF_THE_TOUCH_PANEL.includes(feature.id); },

        hint(feature) {
            const t = window.AquaI18n.t;
            if (feature.locked) return t('setup.locked');
            if (this.needsTouchPanel(feature)) return t('panel_features.needs_touch_panel');
            if (feature.disturbs_iaqualink) {
                return t(this.chosen(feature) === 'on' ? 'panel_features.iaqualink_on' : 'panel_features.iaqualink_auto');
            }
            const minimum = t('panel_features.minimum', { revision: feature.minimum_revision });
            const evidence = feature.evidence === 'tested'
                ? t('panel_features.tested', { revision: feature.evidence_revision })
                : t('panel_features.not_tested');
            return `${minimum} ${evidence}`;
        },

        get changes() {
            const changes = { ...this.choices };
            for (const feature of this.features) {
                // The server does not accept "on" for these without the touch panel.
                if (this.needsTouchPanel(feature) && this.chosen(feature) === 'on') changes[feature.id] = 'auto';
            }
            return changes;
        },
        get hasChanges() { return Object.keys(this.changes).length > 0; },
        // The reasons why a person must accept a risk before the app saves the changes.
        get revisionRisk() {
            return this.features.some((feature) => this.changes[feature.id] === 'on' && feature.support !== 'supported');
        },
        get iaqualinkRisk() {
            return this.features.some((feature) => this.changes[feature.id] === 'on' && feature.disturbs_iaqualink);
        },
        get hasRisk() { return this.revisionRisk || this.iaqualinkRisk; },
        get canSave() { return this.hasChanges && !this.saving && (!this.hasRisk || this.accepted); },

        async save() {
            if (!this.canSave) return;
            this.error = '';
            this.saving = true;
            try {
                const resp = await fetch('/api/panel-features', {
                    method: 'PUT',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ features: this.changes, accept_risk: this.hasRisk && this.accepted }),
                });
                if (!resp.ok) {
                    const data = await resp.json().catch(() => null);
                    this.error = window.AquaI18n.apiError(data, window.AquaI18n.t('error.settings_write_failed'));
                    return;
                }
                await this.load();
                this.choices = {};
                this.accepted = false;
                this.saved = true;
            } catch (_) {
                this.error = window.AquaI18n.t('error.settings_write_failed');
            } finally {
                this.saving = false;
            }
        },
    };
}
