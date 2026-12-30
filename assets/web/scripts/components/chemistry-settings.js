/**
 * Changes the settings of a chemistry controller (a ChemLink) from the Detailed
 * view, through GET / POST /api/equipment/chemistry/controller.
 *
 * The server says if it can change them now (`can_edit`) and which values the
 * panel accepts (`possible`). The present values come from the pool store. A
 * change is done only when the panel reports it, so the form follows the command
 * until then.
 *
 * `onShown()` is driven by an x-effect on the route.
 */
const CHEMISTRY_FIELDS = [
    { part: 'orp', key: 'setpoint_mv', label: 'chemctl.orp_target', type: 'millivolts' },
    { part: 'orp', key: 'high_alert_mv', label: 'chemctl.orp_high_alert', type: 'millivolts' },
    { part: 'orp', key: 'low_alert_mv', label: 'chemctl.orp_low_alert', type: 'millivolts' },
    { part: 'orp', key: 'feed_seconds', label: 'chemctl.orp_feed', type: 'feed' },
    { part: 'orp', key: 'delay_minutes', label: 'chemctl.orp_delay', type: 'minutes' },
    { part: 'orp', key: 'wait_for_ph', label: 'chemctl.wait_for_ph', type: 'boolean' },
    { part: 'orp', key: 'stop_ph', label: 'chemctl.stop_ph', type: 'boolean' },
    { part: 'ph', key: 'setpoint', label: 'chemctl.ph_target', type: 'ph' },
    { part: 'ph', key: 'high_alert', label: 'chemctl.ph_high_alert', type: 'ph' },
    { part: 'ph', key: 'low_alert', label: 'chemctl.ph_low_alert', type: 'ph' },
    { part: 'ph', key: 'feed_seconds', label: 'chemctl.ph_feed', type: 'feed' },
    { part: 'ph', key: 'delay_minutes', label: 'chemctl.ph_delay', type: 'minutes' },
];
const CONTINUOUS_FEED = 'continuous';

function chemistrySettings() {
    return {
        possible: {},
        canEdit: false,
        open: false,
        busy: false,
        choices: {},      // 'orp.setpoint_mv' -> value that the user picked and did not save yet
        result: '',       // '' | 'applied' | 'failed' | 'unconfirmed'
        error: '',

        async onShown() {
            try {
                const resp = await fetch('/api/equipment/chemistry/controller');
                if (!resp.ok) return;
                const data = await resp.json();
                this.possible = data.possible;
                this.canEdit = data.can_edit;
            } catch (_) { /* offline: keep the last state */ }
        },

        get visible() { return this.canEdit && this.shownFields.length > 0; },
        get shownFields() {
            const controller = Alpine.store('pool').chemistryController;
            return CHEMISTRY_FIELDS.filter((field) => controller?.[field.part] && this.possible[field.part]);
        },

        id(field) { return field.part + '.' + field.key; },

        // The present value, or null if the app does not know it.
        current(field) {
            const part = Alpine.store('pool').chemistryController?.[field.part];
            if (!part) return null;
            return (field.type === 'feed' && part.feed_continuous) ? CONTINUOUS_FEED : part[field.key];
        },

        options(field) {
            const part = this.possible[field.part];
            const values = field.type === 'feed' ? [...part.feed_seconds, CONTINUOUS_FEED] : part[field.key];
            const now = this.current(field);
            return values.includes(now) || now === null ? values : [now, ...values];
        },

        chosen(field) { return this.choices[this.id(field)] ?? this.current(field); },
        choose(field, index) {
            const value = this.options(field)[index];
            this.result = '';
            if (value === undefined || value === this.current(field)) delete this.choices[this.id(field)];
            else this.choices[this.id(field)] = value;
        },

        valueLabel(field, value) {
            const i18n = window.AquaI18n;
            const unit = (number, name) => i18n.formatNumber(number, { style: 'unit', unit: name, unitDisplay: 'short' });
            switch (field.type) {
            case 'millivolts': return `${i18n.formatNumber(value)} mV`;
            case 'ph':         return i18n.formatNumber(value, { minimumFractionDigits: 1 });
            case 'minutes':    return unit(value, 'minute');
            case 'boolean':    return i18n.t(value ? 'common.yes' : 'common.no');
            default:
                if (value === CONTINUOUS_FEED) return i18n.t('chemctl.continuous');
                return value < 60 ? unit(value, 'second') : unit(value / 60, 'minute');
            }
        },

        // The body for the server: only what the user changed.
        get changes() {
            const body = {};
            for (const field of this.shownFields) {
                const value = this.choices[this.id(field)];
                if (value === undefined || value === this.current(field)) continue;
                body[field.part] ??= {};
                if (value === CONTINUOUS_FEED) body[field.part].feed_continuous = true;
                else body[field.part][field.key] = value;
            }
            return body;
        },
        get hasChanges() { return Object.keys(this.changes).length > 0; },

        async save() {
            if (this.busy || !this.hasChanges) return;
            this.busy = true;
            this.result = '';
            this.error = '';
            try {
                const resp = await fetch('/api/equipment/chemistry/controller', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(this.changes),
                });
                const data = await resp.json().catch(() => null);
                if (!resp.ok) {
                    this.error = window.AquaI18n.apiError(data, window.AquaI18n.t('chemctl.change_failed'));
                    return;
                }
                const outcome = await Alpine.store('pool').awaitCommandOutcome(data.command_id);
                this.result = String(outcome).toLowerCase();
                if (outcome === 'Applied') this.choices = {};
            } catch (_) {
                this.error = window.AquaI18n.t('chemctl.change_failed');
            } finally {
                this.busy = false;
            }
        },

        get resultText() {
            if (this.busy) return window.AquaI18n.t('chemctl.change_busy');
            if (this.result === 'applied') return window.AquaI18n.t('chemctl.change_applied');
            if (this.result === 'failed') return window.AquaI18n.t('chemctl.change_failed');
            return this.result ? window.AquaI18n.t('chemctl.change_unconfirmed') : '';
        },
    };
}
