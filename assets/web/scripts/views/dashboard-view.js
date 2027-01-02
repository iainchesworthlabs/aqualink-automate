/**
 * Dashboard View — Component logic for the main dashboard
 */
function dashboardView() {
    return {
        get lastUpdateText() {
            const lu = Alpine.store('pool').lastUpdate;
            if (!lu) return '';
            return window.AquaI18n.formatTime(lu);
        },

        // ---- Equipment grouping ----------------------------------------
        // Heaters get their own setpoint+toggle block; the controllable
        // (toggleable) devices become switches; everything else
        // (configurable-but-not-controllable, e.g. sensors) is read-only.
        // The chlorinator is surfaced in the Water Chemistry section, not here.
        isHeater(b) {
            return b.device_type === 'Heater' || (b.label && b.label.toLowerCase().includes('heat'));
        },

        // Which body's water temperature a heater row displays.
        heaterTempField(b) {
            return (b.label || '').toLowerCase().includes('spa') ? 'spaTemp' : 'poolTemp';
        },

        heaterButtons() {
            return Alpine.store('pool').buttons.filter(b => this.isHeater(b));
        },

        controlButtons() {
            return Alpine.store('pool').buttons.filter(b => b.controllable && !this.isHeater(b));
        },

        settableLights() {
            return Alpine.store('pool').buttons.filter(b => b.light_settable);
        },

        otherButtons() {
            return Alpine.store('pool').buttons.filter(b => !b.controllable && b.device_type !== 'Chlorinator');
        }
    };
}
