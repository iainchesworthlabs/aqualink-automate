/**
 * Changes the set points that only the installer menus of the panel have: the
 * freeze protection and the second pool set point.
 *
 * GET /api/equipment/setpoints gives the values that the panel accepts
 * (`possible`), or null if the app cannot change the set point now. Each change
 * is sent alone and followed until the panel reports it, because the panel can
 * show only one page at a time.
 *
 * `onShown()` is driven by an x-effect on the route.
 */
const PANEL_SET_POINTS = [
    { key: 'freeze_protect', label: 'detail.freeze_setpoint', now: (pool) => pool.freezeProtect },
    { key: 'pool_2', label: 'detail.pool_setpoint_2', now: (pool) => pool.poolSetpoint2 === '--' ? null : pool.poolSetpoint2 },
];

function panelSetPoints() {
    const sameDegree = (one, other) => one != null && other != null && Math.abs(one - other) < 0.3;
    return {
        possible: {},
        open: false,
        busy: false,
        choices: {},      // 'pool_2' -> value in Celsius that the user picked and did not save yet
        result: '',       // '' | 'applied' | 'failed' | 'unconfirmed'
        error: '',

        async onShown() {
            try {
                const resp = await fetch('/api/equipment/setpoints');
                if (resp.ok) this.possible = (await resp.json()).possible ?? {};
            } catch (_) { /* offline: keep the last state */ }
        },

        get shownFields() { return PANEL_SET_POINTS.filter((field) => this.possible[field.key]?.length > 0); },

        // The present value in Celsius, or null if the app does not know it.
        current(field) { return field.now(Alpine.store('pool'))?.celsius ?? null; },

        options(field) {
            const values = this.possible[field.key];
            const now = this.current(field);
            return now === null || values.some((value) => sameDegree(value, now)) ? values : [now, ...values];
        },
        isChosen(field, value) { return sameDegree(this.choices[field.key] ?? this.current(field), value); },
        choose(field, index) {
            const value = this.options(field)[index];
            this.result = '';
            if (value === undefined || sameDegree(value, this.current(field))) delete this.choices[field.key];
            else this.choices[field.key] = value;
        },
        valueLabel(value) { return Alpine.store('pool')._displayTemp({ celsius: value }); },

        get changes() { return this.shownFields.filter((field) => this.choices[field.key] !== undefined); },

        async save() {
            if (this.busy || this.changes.length === 0) return;
            this.busy = true;
            this.result = '';
            this.error = '';
            try {
                for (const field of this.changes) {
                    const resp = await fetch('/api/equipment/setpoints', {
                        method: 'POST',
                        headers: { 'Content-Type': 'application/json' },
                        body: JSON.stringify({ [field.key]: this.choices[field.key] }),
                    });
                    const data = await resp.json().catch(() => null);
                    if (!resp.ok) {
                        this.error = window.AquaI18n.apiError(data, window.AquaI18n.t('chemctl.change_failed'));
                        return;
                    }
                    const outcome = await Alpine.store('pool').awaitCommandOutcome(data[field.key].command_id);
                    this.result = String(outcome).toLowerCase();
                    await Alpine.store('pool')._fetchEquipment();
                    if (outcome !== 'Applied') return;
                    delete this.choices[field.key];
                }
            } catch (_) {
                this.error = window.AquaI18n.t('chemctl.change_failed');
            } finally {
                this.busy = false;
                await this.onShown();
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
