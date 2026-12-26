/**
 * Spa Link card in Settings: what each button of the Spa Link remote does
 * (GET / POST /api/equipment/spa-link).
 *
 * The panel has this list only in its menus. A read or a change can thus take
 * some minutes, and the card asks for the progress while it continues. The card
 * is hidden unless the server says that it can open these menus (`can_edit`).
 *
 * `onShown()` / `onHidden()` are driven by an x-effect on the route.
 */
const SPA_LINK_REFRESH_MS = 2_000;

function spaLinkCard() {
    let timer = null;   // outside the reactive state: the x-effect must not track it

    return {
        state: null,       // last /api/equipment/spa-link body
        choices: {},       // button number -> function that the user picked and did not save yet
        error: '',

        onShown() { this.load(); },
        onHidden() { this.stopTimer(); },
        destroy() { this.stopTimer(); },

        stopTimer() {
            if (timer) { clearTimeout(timer); timer = null; }
        },

        async load() {
            try {
                const resp = await fetch('/api/equipment/spa-link');
                if (resp.ok) this.apply(await resp.json());
            } catch (_) { /* offline: keep the last state */ }
            this.stopTimer();
            if (this.busy) timer = setTimeout(() => this.load(), SPA_LINK_REFRESH_MS);
        },

        apply(state) {
            const wasWriting = !!this.state && this.state.status === 'writing';
            this.state = state;
            if (wasWriting && state.status === 'done') this.choices = {};
        },

        get canEdit() { return !!(this.state && this.state.can_edit); },
        get busy() { return !!this.state && (this.state.status === 'reading' || this.state.status === 'writing'); },
        get buttons() { return this.state ? this.state.buttons : []; },
        get functions() { return this.state ? this.state.functions : []; },
        get hasNumbers() { return this.functions.some((name) => / \(\d+\)$/.test(name)); },

        chosen(button) { return this.choices[button.button] ?? button.function ?? ''; },
        choose(button, name) {
            if (name === button.function) delete this.choices[button.button];
            else this.choices[button.button] = name;
        },
        // The list row of the panel has no number for a name that repeats, so the
        // function of a button can be a name that is not in the list.
        options(button) {
            const known = button.function && !this.functions.includes(button.function);
            return known ? [button.function, ...this.functions] : this.functions;
        },

        get changes() {
            return this.buttons
                .filter((button) => this.functions.includes(this.choices[button.button]) && this.choices[button.button] !== button.function)
                .map((button) => ({ button: button.button, function: this.choices[button.button] }));
        },

        get statusText() {
            const status = this.state ? this.state.status : 'idle';
            if (status === 'idle') return this.functions.length ? '' : window.AquaI18n.t('spalink.read_first');
            return window.AquaI18n.t('spalink.status_' + status);
        },

        read() { return this.send({ action: 'read' }); },
        save() { return this.changes.length ? this.send({ action: 'assign', buttons: this.changes }) : Promise.resolve(); },

        async send(body) {
            this.error = '';
            try {
                const resp = await fetch('/api/equipment/spa-link', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(body),
                });
                const data = await resp.json().catch(() => null);
                if (!resp.ok) {
                    this.error = window.AquaI18n.apiError(data, window.AquaI18n.t('spalink.status_failed'));
                    return;
                }
                this.apply(data);
                await this.load();
            } catch (_) {
                this.error = window.AquaI18n.t('spalink.status_failed');
            }
        },
    };
}
