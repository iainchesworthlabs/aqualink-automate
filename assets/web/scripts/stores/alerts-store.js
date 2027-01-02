/**
 * Alerts Store — tracks active fault conditions raised by the backend
 * AlertMonitor (WS3) and surfaces them as toasts + a persistent nav badge.
 *
 * WebSocket payload mapping (/ws/equipment):
 *   AlertTransition -> { condition, state: "raised"|"cleared", ts, detail }
 *   SystemStateUpdate (sent on connect) -> { alerts: [ <AlertTransition payload>, ... ] }
 */

// Catalog keys for the known condition keys (falls back to the raw key).
const ALERT_LABEL_KEYS = {
    chlorinator_fault: 'alert.chlorinator_fault',
    chlorinator_warning: 'alert.chlorinator_warning',
    heater_fault: 'alert.heater_fault',
    spa_not_warming: 'alert.spa_not_warming',
    salt_low: 'alert.salt_low',
    service_mode: 'alert.service_mode',
    timeout_mode: 'alert.timeout_mode',
    serial_comms_loss: 'alert.serial_comms_loss',
    temperature_stale: 'alert.temperature_stale',
    device_lost_comms: 'alert.device_lost_comms',
    replies_paused: 'alert.replies_paused',
    panel_clock_wrong: 'alert.panel_clock_wrong',
    iaqualink_stuck: 'alert.iaqualink_stuck',
};

// Catalog keys for the device kinds that device_lost_comms and heater_fault can name.
const ALERT_DEVICE_KEYS = {
    chlorinator: 'alert_device.chlorinator',
    heater: 'alert_device.heater',
    heat_pump: 'alert_device.heat_pump',
    chemistry_controller: 'alert_device.chemistry_controller',
    light: 'alert_device.light',
    pump: 'alert_device.pump',
    controller: 'alert_device.controller',
};

document.addEventListener('alpine:init', () => {
    Alpine.store('alerts', {
        // condition key -> { detail, ts }
        active: {},

        label(condition) {
            const key = ALERT_LABEL_KEYS[condition];
            return key ? window.AquaI18n.t(key) : condition;
        },

        // Translated detail text: built from condition + structured params
        // (alert_detail.<condition> catalog templates) when the backend sent
        // them; otherwise the backend's English detail passes through.
        detailText(condition, entry) {
            const api = window.AquaI18n;
            const key = 'alert_detail.' + condition;
            if (entry && entry.params && api.has(key)) {
                const params = { ...entry.params };
                // Chlorinator conditions carry the raw health enum name; map it
                // to its translated label (falls back to the raw name).
                if (params.health) {
                    const hk = window.AquaUI.swgHealthKey(params.health);
                    params.health = hk ? api.t(hk) : String(params.health).replace(/_/g, ' ');
                }
                // temperature_stale carries the affected body as a wire token
                // ("pool"/"spa"); map it to the translated body name.
                if (params.body) {
                    const bk = { pool: 'common.pool', spa: 'common.spa' }[String(params.body).toLowerCase()];
                    params.body = bk ? api.t(bk) : params.body;
                }
                // device_lost_comms lists the silent devices as { kind, id }; map
                // each kind to its translated name and keep the bus address, which
                // tells two devices of the same kind apart.
                const deviceName = (device) => {
                    const dk = ALERT_DEVICE_KEYS[device.kind];
                    return `${dk ? api.t(dk) : device.kind} (${device.id})`;
                };
                if (Array.isArray(params.devices)) {
                    params.devices = params.devices.map(deviceName).join(', ');
                }
                // heater_fault lists the heaters as { kind, id, faults }.
                if (Array.isArray(params.heaters)) {
                    params.heaters = params.heaters
                        .map((heater) => `${deviceName(heater)}: ${window.AquaUI.heaterFaultsLabel(heater.faults)}`)
                        .join('; ');
                }
                return api.t(key, params);
            }
            return (entry && entry.detail) || '';
        },

        get count() {
            return Object.keys(this.active).length;
        },

        get hasAlerts() {
            return this.count > 0;
        },

        // List form for rendering (sorted by key for stable display). `detail`
        // is the translated text (localized template when params arrived).
        get list() {
            return Object.keys(this.active)
                .sort()
                .map((key) => ({
                    condition: key,
                    label: this.label(key),
                    ...this.active[key],
                    detail: this.detailText(key, this.active[key]),
                }));
        },

        // Quick Controls tells about a fault in its own words, so a technical message would only confuse.
        _show(text, type, duration) {
            if (!Alpine.store('simple').isOpen) Alpine.store('toast').show(text, type, duration);
        },

        handleEvent(msg) {
            if (!msg) return;

            // The connect frame lists the alerts that are raised now. Replace the
            // whole set, so an alert that cleared while this page was disconnected
            // goes away. These are not new events, so no toast is shown.
            if (msg.type === 'SystemStateUpdate' && Array.isArray(msg.payload?.alerts)) {
                const current = {};
                for (const alert of msg.payload.alerts) {
                    if (!alert || !alert.condition) continue;
                    current[alert.condition] = { detail: alert.detail || '', params: alert.params || null, ts: alert.ts || 0 };
                }
                this.active = current;
                return;
            }

            if (msg.type !== 'AlertTransition') return;

            const p = msg.payload || {};
            const condition = p.condition;
            if (!condition) return;

            if (p.state === 'raised') {
                // Reassign the object so Alpine's reactivity sees the change.
                const entry = { detail: p.detail || '', params: p.params || null, ts: p.ts || 0 };
                this.active = { ...this.active, [condition]: entry };
                this._show(window.AquaI18n.t('alert.raised', { label: this.label(condition), detail: this.detailText(condition, entry) || window.AquaI18n.t('alert.fault_detected') }), 'error', 8000);
            } else {
                const next = { ...this.active };
                delete next[condition];
                this.active = next;
                this._show(window.AquaI18n.t('alert.cleared', { label: this.label(condition) }), 'info', 4000);
            }
        },
    });
});
