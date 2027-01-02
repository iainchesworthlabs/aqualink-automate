/**
 * Simple View — a screen for a person who only wants to use the pool or the spa.
 *
 * It shows what the server reports and has no state of its own, so it stays correct when a
 * person uses the panel at the same time. It adapts to the installation: a pool, a spa, or
 * both, and only the equipment that is there. All commands go through the pool store.
 */

// The time for the equipment to report its new state after the command is done.
const SIMPLE_STEP_TIMEOUT_MS = 20000;
const SIMPLE_STEP_POLL_MS = 250;
const SIMPLE_DONE_SHOWN_MS = 2500;
// A spa heater switches off slightly below its target.
const SPA_READY_MARGIN_C = 0.6;
// Return to this screen when nobody uses the full interface.
const SIMPLE_RETURN_MS = 5 * 60 * 1000;
// The time until an open screen shows a selection or an order that a person changed on a different device.
const SIMPLE_REFRESH_MS = 60 * 1000;
const SIMPLE_START_KEY = 'startWithSimpleScreen';

// Equipment that people switch for a swim, by device type or by words in its name.
const SIMPLE_SHOWN_TYPES = ['light', 'spillover'];
const SIMPLE_SHOWN_WORDS = ['light', 'jet', 'blow', 'fall', 'fountain', 'spill', 'bubbl', 'feature', 'deck', 'slide'];
const SIMPLE_HIDDEN_TYPES = ['pump', 'heater', 'chlorinator', 'cleaner', 'sprinkler'];

document.addEventListener('alpine:init', () => {
    Alpine.store('simple', {
        // The choices of the user, by device label: { show, spaOn, spaOff }, each { label: bool }.
        // The names are stable, but the device ids are not. `confirmed` ends the first-time setup.
        // `order` has the labels in the order of the user. Other equipment comes after them.
        // `help` is the person that the help screens tell people to call.
        choices: { show: {}, spaOn: {}, spaOff: {}, order: [], confirmed: false, help: { name: '', phone: '' } },
        loaded: false,
        isOpen: false,
        startHere: localStorage.getItem(SIMPLE_START_KEY) === 'true',

        apply(saved) {
            this.choices = {
                show: { ...saved?.show }, spaOn: { ...saved?.spaOn }, spaOff: { ...saved?.spaOff },
                order: Array.isArray(saved?.order) ? [...saved.order] : [],
                confirmed: saved?.confirmed === true,
                help: { name: String(saved?.help?.name ?? ''), phone: String(saved?.help?.phone ?? '') }
            };
            this.loaded = true;
        },

        setStartHere(start) {
            this.startHere = start;
            localStorage.setItem(SIMPLE_START_KEY, String(start));
        },

        // The selection is the same for all users, so the server takes it only from an administrator.
        get canSelect() {
            return Alpine.store('auth').can('system.admin');
        },

        // Ask only a person who can save the answer, and only when there is equipment to show.
        get needsSetup() {
            return this.loaded && !this.choices.confirmed && this.canSelect
                && Alpine.store('pool').buttons.length > 0;
        },

        choose(kind, button, value) {
            return this._save({ [kind]: { ...this.choices[kind], [button.label]: value } });
        },

        // Move equipment one place up (-1) or down (1) in the list, and thus on the screen.
        move(button, step, clicked) {
            const labels = this.candidates().map((b) => b.label);
            const from = labels.indexOf(button.label);
            const to = from + step;
            if (from < 0 || to < 0 || to >= labels.length) return;
            labels.splice(to, 0, ...labels.splice(from, 1));
            // Equipment that is not there now, for example after a change of its name, keeps its entry.
            const absent = this.choices.order.filter((label) => !labels.includes(label));
            // The row moves in the page, which takes the focus away from the button.
            Alpine.nextTick(() => (clicked.disabled ? clicked.parentElement.querySelector('button:not(:disabled)') : clicked)?.focus());
            return this._save({ order: [...labels, ...absent] });
        },

        setContact(name, phone) {
            return this._save({ help: { name: name.trim(), phone: phone.trim() } });
        },

        finishSetup() {
            return this._save({ confirmed: true });
        },

        async _save(change) {
            const previous = this.choices;
            this.choices = { ...previous, ...change };
            // Send one change after the other, because a person can press the arrows quickly.
            const wait = this._saving;
            let done;
            this._saving = new Promise((resolve) => { done = resolve; });
            await wait;
            let saved = false;
            try {
                const resp = await fetch('/api/preferences', {
                    method: 'PUT',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ ui: { simple: this.choices } })
                });
                saved = resp.ok;
            } catch (_) { /* reported below */ }
            if (!saved) {
                this.choices = previous;
                Alpine.store('toast').show(window.AquaI18n.t('simple.save_failed'), 'error');
            }
            done();
            return saved;
        },

        // The equipment that a person can put on the screen, in the order of the user.
        candidates() {
            const place = (button) => {
                const index = this.choices.order.indexOf(button.label);
                return index < 0 ? Infinity : index;
            };
            const found = Alpine.store('pool').buttons.filter((b) => b.controllable
                && !SIMPLE_HIDDEN_TYPES.includes(String(b.device_type || '').toLowerCase())
                && !this._isSpaSwitch(b) && !/pump|filter|heat/i.test(b.label || ''));
            return found.sort((a, b) => (place(a) === place(b) ? 0 : place(a) - place(b)));
        },

        isShown(button) {
            const chosen = this.choices.show[button.label];
            if (chosen !== undefined) return chosen;
            const label = this._names(button);
            return SIMPLE_SHOWN_TYPES.includes(String(button.device_type || '').toLowerCase())
                || SIMPLE_SHOWN_WORDS.some((word) => label.includes(word));
        },

        // Only what a person selected, because this switches equipment on.
        startsWithSpa(button) {
            return this.choices.spaOn[button.label] === true;
        },

        stopsWithSpa(button) {
            const chosen = this.choices.spaOff[button.label];
            if (chosen !== undefined) return chosen;
            const label = this._names(button);
            if (/swim|pool/.test(label)) return false;
            return /spa|jet|blow|bubbl/.test(label);
        },

        _names(button) {
            return `${button.label || ''} ${button.display_label || ''}`.toLowerCase();
        },

        // "Spa" and "Spa Mode" switch the water, which the spa card does.
        _isSpaSwitch(button) {
            return /^spa( mode)?$/i.test(String(button.label || '').trim());
        }
    });
});

function simpleView() {
    const pool = () => Alpine.store('pool');
    const t = (key, params) => window.AquaI18n.t(key, params);
    const active = (button) => !!button && window.AquaUI.isActiveStatus(button.status);
    const celsius = (value) => {
        const number = parseFloat(value && typeof value === 'object' ? value.celsius : value);
        return isNaN(number) ? null : number;
    };
    const reading = (value) => {
        const number = parseFloat(value);
        return isNaN(number) || number === 0 ? null : number;
    };

    const view = {
        // The Linux wall panel (panel/) has this handler. It opens the setup of the panel itself.
        panelHandler: window.webkit?.messageHandlers?.panel,

        // The steps of the last start or stop: { kind, steps: [{ label, state }], failed }.
        job: null,

        // ---- Installation ------------------------------------------------
        get hasSpa() { return pool()._bodyIds().includes('spa'); },
        get hasPool() { return !this.hasSpa || pool()._bodyIds().includes('pool'); },

        get spaHeater() {
            const heaters = pool().buttons.filter((b) => String(b.device_type).toLowerCase() === 'heater');
            return heaters.find((b) => pool()._heaterBodyFor(b) === 'spa') || null;
        },

        get pump() {
            return pool().buttons.find((b) => String(b.device_type).toLowerCase() === 'pump' && b.controllable) || null;
        },

        /** What the setup tells the user that it found. */
        get foundText() {
            const bodies = this.hasSpa && this.hasPool ? 'both' : (this.hasSpa ? 'spa' : 'pool');
            return t(`simple.found_${bodies}`);
        },

        // ---- Water quality -----------------------------------------------
        /**
         * Returns { state, problems: [text], missing: [name] }. The state is 'attention', 'unknown'
         * (no measurements), 'partial' (no problem in the values that are measured), or 'ok'. Salt
         * alone does not show that the water is okay, and many pools measure only that.
         */
        get water() {
            const values = { salt: reading(pool().saltPpm), ph: reading(pool().ph), orp: reading(pool().orp) };
            const problems = [];
            for (const [name, value] of Object.entries(values)) {
                const { badMin, badMax } = this._limits(name);
                if (value === null || (value >= badMin && value <= badMax)) continue;
                const shown = window.AquaI18n.formatNumber(value, name === 'ph' ? 1 : 0);
                problems.push(t(`simple.${name}_${value < badMin ? 'low' : 'high'}`, { value: shown }));
            }
            problems.push(...this._chlorinatorProblems(problems.length > 0));

            const missing = [];
            if (values.ph === null) missing.push(t('chem.ph'));
            if (values.orp === null) missing.push(t('simple.sanitizer'));
            let state = missing.length ? 'partial' : 'ok';
            if (Object.values(values).every((value) => value === null)) state = 'unknown';
            if (problems.length) state = 'attention';
            return { state, problems, missing };
        },

        _limits(name) {
            let saved = {};
            try {
                saved = JSON.parse(localStorage.getItem(window.AquaUI.CHEMISTRY_BANDS_KEY) || '{}');
            } catch (_) { /* use the defaults */ }
            return { ...window.AquaUI.CHEMISTRY_BAND_DEFAULTS[name], ...saved[name] };
        },

        _chlorinatorProblems(saltReported) {
            if (!pool().chlorinatorPresent) return [];
            const normal = ['Ok', 'TurningOff', 'Unknown', '--'];
            // The chlorinator also reports no flow when the pump is off, which is not a problem.
            if (pool().pumpState !== 'running') normal.push('Warning_NoFlow');
            if (saltReported) normal.push('Warning_LowSalt', 'Warning_HighSalt');
            const flags = pool().chlorinatorHealthFlags.length ? pool().chlorinatorHealthFlags : [pool().chlorinatorHealth];
            const problems = flags.filter((flag) => !normal.includes(flag)).map((flag) => {
                const key = window.AquaUI.swgHealthKey(flag);
                return t('simple.chlorinator_problem', { problem: key ? t(key) : String(flag).replace(/_/g, ' ') });
            });
            if (!problems.length && pool().swgGeneratingReason === 'Off' && pool().pumpState === 'running') {
                problems.push(t('simple.chlorinator_off'));
            }
            return problems;
        },

        // ---- Temperatures ------------------------------------------------
        note(field) {
            return pool().tempFreshness(field) === 'stale' ? pool().tempCaption(field) : '';
        },

        /**
         * With one filter pump, the water goes to the pool or to the spa, and the controller measures
         * only that water. The other one rests, and its card has no temperature.
         */
        get isPoolResting() { return this.hasSpa && this.hasPool && !pool().hasSeparateEquipment && this.spaOn; },
        get isSpaResting() { return !pool().hasSeparateEquipment && !this.spaOn && !this.job; },

        /** The old temperature of a card that rests, in small text. */
        lastTemp(field, text) {
            return pool().tempHas(field) ? `${text} · ${pool().tempCaption(field)}` : '';
        },

        /** The words in place of a temperature that is not there, or ''. */
        noTemp(field) {
            return pool().tempHas(field) ? '' : pool().tempReason(field);
        },

        // ---- Spa ---------------------------------------------------------
        get spaOn() {
            return this.hasPool ? pool().spaModeActive : active(this.spaHeater);
        },

        /** 'off' | 'ready' | 'heating' | 'unheated' */
        get spaState() {
            if (!this.spaOn) return 'off';
            const now = celsius(pool()._spaTempRaw), target = celsius(pool().spaSetpoint);
            if (now !== null && target !== null && now >= target - SPA_READY_MARGIN_C
                && pool().tempFreshness('spaTemp') === 'live') return 'ready';
            return active(this.spaHeater) ? 'heating' : 'unheated';
        },

        /** Does the panel keep the water of the spa moving after heating? */
        get isSpaCooling() {
            // With separate equipment, the pump that cools down can also be the one of the pool.
            return pool().heaterCooldown
                && (!pool().hasSeparateEquipment || (pool().bodyPumpState('spa') === 'running' && !active(this.spaHeater)));
        },

        get spaText() {
            if (this.isSpaCooling) return t(pool().panelActivity === 'SolarHeatHold' ? 'simple.solar_hold' : 'simple.cooldown');
            const target = pool()._displayTemp(pool().spaSetpoint);
            if (this.spaState === 'heating') return t('simple.spa_heating', { target });
            if (this.spaState === 'unheated') return t(this.spaHeater ? 'simple.spa_unheated' : 'simple.spa_on');
            return t(this.spaState === 'off' ? 'common.off' : `simple.spa_${this.spaState}`);
        },

        get canUseSpa() {
            return this.canCommand && Alpine.store('auth').can('equipment.control.heater')
                && !(this.job && !this.job.finished);
        },

        startSpa() {
            const steps = [];
            if (pool().hasSeparateEquipment) {
                steps.push(this._step('simple.step_spa_pump_on', () => pool().bodyPumpState('spa') === 'running', () => pool().setBodyPump('spa', true)));
            } else if (this.hasPool) {
                steps.push(this._step('simple.step_spa_on', () => pool().spaModeActive, () => pool().toggleSpaMode(true)));
            } else if (this.pump) {
                steps.push(this._step('simple.step_pump_on', () => active(this.pump), () => pool().toggleButton(this.pump.id)));
            }
            if (this.spaHeater) {
                steps.push(this._step('simple.step_heater_on', () => active(this.spaHeater),
                    () => pool().setHeaterMode(this.spaHeater, true)));
            }
            steps.push(...this._deviceSteps('simple.step_device_on', (b) => Alpine.store('simple').startsWithSpa(b), true));
            return this._run('start', steps);
        },

        stopSpa() {
            const steps = [];
            if (this.spaHeater) {
                steps.push(this._step('simple.step_heater_off', () => !active(this.spaHeater),
                    () => pool().setHeaterMode(this.spaHeater, false)));
            }
            steps.push(...this._deviceSteps('simple.step_device_off', (b) => Alpine.store('simple').stopsWithSpa(b), false));
            if (pool().hasSeparateEquipment) {
                // The pool has its own pump, which must not change.
                const step = this._step('simple.step_spa_pump_off', () => pool().bodyPumpState('spa') === 'off' || this.isSpaCooling,
                    () => pool().setBodyPump('spa', false));
                step.isNeeded = () => pool().bodyPumpState('spa') !== 'off';
                steps.push(step);
            } else if (this.hasPool) {
                const step = this._step('simple.step_spa_off', () => !pool().spaModeActive || pool().heaterCooldown,
                    () => pool().toggleSpaMode(false));
                // The first command can be lost, so another press during a cooldown sends it again.
                step.isNeeded = () => pool().spaModeActive;
                steps.push(step);
            }
            return this._run('stop', steps);
        },

        retry() {
            return this.job.kind === 'start' ? this.startSpa() : this.stopSpa();
        },

        /** One step for each selected device that does not have the state `on`. */
        _deviceSteps(key, isSelected, on) {
            return Alpine.store('simple').candidates().filter((b) => isSelected(b) && active(b) !== on)
                .map(({ id, label, display_label }) => this._step(key,
                    () => active(pool().buttons.find((b) => b.id === id)) === on,
                    () => pool().toggleButton(id), { device: display_label || label }));
        },

        _step(key, isDone, run, params) {
            return { label: t(key, params), state: 'waiting', isDone, run };
        },

        // One step at a time, because the controller does one command at a time.
        async _run(kind, steps) {
            if (!this.canUseSpa) return;
            this.job = { kind, steps, finished: false, failed: false };
            const job = this.job;
            for (const step of job.steps) {
                // Do not start the heater or the jets if the water does not flow through the spa.
                if (kind === 'start' && job.steps[0].state === 'failed') break;
                step.state = 'running';
                if (!step.isDone() || step.isNeeded?.()) {
                    // The result comes some minutes later if the panel lets the heater cool down first.
                    let isAnswered = false;
                    pool().refusedStatus = null;
                    const answer = step.run().finally(() => { isAnswered = true; });
                    while (!isAnswered && !pool().heaterCooldown) {
                        await Promise.race([answer, new Promise((resolve) => setTimeout(resolve, SIMPLE_STEP_POLL_MS))]);
                    }
                    // Nothing changes after a command that the server refused.
                    if (pool().refusedStatus === null) await this._waitUntil(step.isDone);
                }
                step.state = step.isDone() ? 'done' : 'failed';
                step.isBusy = pool().refusedStatus === HTTP_CONFLICT;
                job.failed = job.failed || step.state === 'failed';
            }
            job.finished = true;
            if (!job.failed) {
                setTimeout(() => { if (this.job === job) this.job = null; }, SIMPLE_DONE_SHOWN_MS);
            }
        },

        async _waitUntil(isDone) {
            const end = Date.now() + SIMPLE_STEP_TIMEOUT_MS;
            while (!isDone() && Date.now() < end && Alpine.store('system').commandsEnabled) {
                await new Promise((resolve) => setTimeout(resolve, SIMPLE_STEP_POLL_MS));
            }
        },

        // ---- Equipment ---------------------------------------------------
        // The controller calls most equipment only "auxiliary", so the name gives a better icon.
        asTile(button) {
            return String(button.device_type).toLowerCase() === 'auxillary' ? { ...button, device_type: '' } : button;
        },

        get tiles() {
            const store = Alpine.store('simple');
            return store.candidates().filter((b) => store.isShown(b));
        }
    };

    // Copy the descriptors, because a spread reads each getter one time and keeps only its value.
    return Object.defineProperties(view, Object.getOwnPropertyDescriptors(simpleHelp()));
}
