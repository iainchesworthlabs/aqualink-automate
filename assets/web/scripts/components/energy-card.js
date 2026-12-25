/**
 * Energy card: estimated electricity use and cost (GET /api/energy).
 *
 * The server works out every figure from run time and the rated watts entered in
 * Settings; this component only displays them. It backs both the one-line
 * summary on the dashboard and the card with the daily chart in the Trends view.
 *
 * `onShown()` / `onHidden()` are driven by an x-effect on the route, so nothing
 * is polled while neither view is open.
 */
const ENERGY_REFRESH_MS = 60_000;

function energyCard() {
    let timer = null;   // outside the reactive state: the x-effect must not track it

    return {
        data: null,            // last /api/energy body
        available: true,       // false once the server answers 503 (energy service not running)
        selectedDate: null,    // day picked in the chart; null follows today

        onShown() {
            if (timer) return;
            timer = setInterval(() => this.load(), ENERGY_REFRESH_MS);
            this.load();
        },

        onHidden() {
            if (timer) { clearInterval(timer); timer = null; }
        },

        destroy() { this.onHidden(); },

        async load() {
            try {
                const resp = await fetch('/api/energy');
                if (resp.status === 503) {
                    // The energy service did not start: it cannot appear without a restart.
                    this.available = false;
                    this.data = null;
                    this.onHidden();
                    return;
                }
                if (!resp.ok) return;
                this.available = true;
                this.data = await resp.json();
            } catch (_) { /* offline: keep the last figures */ }
        },

        get enabled() { return !!(this.data && this.data.enabled); },
        // Without a history database the totals last only until the app restarts.
        get notStored() { return !!(this.data && this.data.stored === false); },
        // The server gives no currency when there is no tariff. A cost is null for
        // energy that was used before a tariff was entered.
        get hasCost() { return !!(this.data && this.data.currency); },
        // Days recorded before the last rated wattage was removed are still worth showing.
        get hasDays() { return !!(this.data && this.data.days.length); },

        // One entry per calendar day of the period, oldest first. `day` is null
        // where the server recorded nothing, so a gap stays visible as a gap.
        get days() {
            if (!this.hasDays) return [];
            const byDate = Object.fromEntries(this.data.days.map((d) => [d.date, d]));
            const out = [];
            const end = Date.parse(this.data.to + 'T00:00:00Z');
            for (let t = Date.parse(this.data.from + 'T00:00:00Z'); t <= end; t += 86_400_000) {
                const date = new Date(t).toISOString().slice(0, 10);
                out.push({ date, day: byDate[date] || null });
            }
            return out;
        },

        get maxKwh() { return Math.max(0, ...this.days.map((d) => (d.day ? d.day.kwh : 0))); },
        barHeight(entry) {
            if (!entry.day || this.maxKwh <= 0) return 0;
            return (entry.day.kwh / this.maxKwh) * 100;
        },

        get today() { return (this.data && this.data.days.find((d) => d.date === this.data.today)) || null; },
        get todayKwh() { return this.today ? this.today.kwh : 0; },
        get todayCost() { return this.today ? this.today.cost : 0; },
        get periodKwh() { return this.data ? this.data.days.reduce((sum, d) => sum + d.kwh, 0) : 0; },
        get periodCost() { return this.data ? this.data.days.reduce((sum, d) => (d.cost === null ? sum : (sum ?? 0) + d.cost), null) : null; },

        // The server judges today on the time up to now, so today is partial only
        // when some of it was missed.
        isPartial(entry) { return !!entry.day && !entry.day.complete; },
        get hasPartial() { return this.days.some((d) => this.isPartial(d)); },

        // ---- Day selection ----
        get selected() {
            const days = this.days;
            return days.find((d) => d.date === this.selectedDate) || days[days.length - 1] || null;
        },
        isSelected(entry) { return !!this.selected && this.selected.date === entry.date; },
        select(entry) { this.selectedDate = entry.date; },
        moveSelection(step) {
            const days = this.days;
            const index = days.findIndex((d) => this.isSelected(d));
            const next = days[Math.max(0, Math.min(days.length - 1, index + step))];
            if (next) this.select(next);
        },
        get selectedDevices() {
            const day = this.selected && this.selected.day;
            return day ? day.devices.filter((d) => d.runtime_seconds > 0) : [];
        },
        get selectedSummary() {
            const entry = this.selected;
            if (!entry) return '';
            const date = this.dateLabel(entry.date);
            if (!entry.day) return window.AquaI18n.t('energy.day_no_data', { date });
            return window.AquaI18n.t('energy.day_total', { date, total: this.amount(entry.day.kwh, entry.day.cost) });
        },
        // Panel labels are what the server knows; show the user's own name when there is one.
        deviceName(device) {
            const button = Alpine.store('pool').buttons.find((b) => b.label === device.label);
            return (button && button.display_label) || device.label;
        },

        // ---- Formatting ----
        kwh(value) { return window.AquaI18n.t('energy.kwh_value', { value: window.AquaI18n.formatNumber(value, { maximumFractionDigits: value < 10 ? 2 : 1 }) }); },
        cost(value) { return this.hasCost && value !== null ? window.AquaI18n.formatCurrency(value, this.data.currency) : ''; },
        amount(kwh, cost) { return this.hasCost && cost !== null ? `${this.kwh(kwh)} · ${this.cost(cost)}` : this.kwh(kwh); },
        get wattsLabel() { return window.AquaI18n.t('energy.watts_value', { value: Math.round(this.data ? this.data.estimated_watts : 0) }); },
        runtime(seconds) {
            const t = window.AquaI18n.t;
            const minutes = Math.round(seconds / 60);
            const parts = [];
            if (minutes >= 60) parts.push(t('time.abbr_hours', { n: Math.floor(minutes / 60) }));
            if (minutes % 60 || minutes < 60) parts.push(t('time.abbr_minutes', { n: minutes % 60 }));
            return parts.join(' ');
        },
        dateLabel(date) { return window.AquaI18n.formatDay(date); },
    };
}
