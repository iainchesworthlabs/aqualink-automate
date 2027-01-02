/**
 * Simple Help — tells a person who is not trained what is wrong, and what they can safely do.
 *
 * Quick Controls shows one bar for the most important fault. Its button opens a help screen with
 * some steps, and then a screen with the person to call. Nothing here sends a command by itself.
 * simpleView() includes these members, so `this` has the members of both.
 */

// The limit for a spa from the US Consumer Product Safety Commission. Panels with Fahrenheit
// report 104 °F, which is 40 °C after a small rounding error.
const SPA_MAX_C = 40;
const SPA_ROUNDING_C = 0.05;
// A chlorinator needs some time to see the flow after the start of the pump.
const FLOW_DELAY_MS = 60 * 1000;
const FLOW_CHECK_MS = 2 * 60 * 1000;
const HELP_TICK_MS = 5000;
const HTTP_CONFLICT = 409;

function simpleHelp() {
    const pool = () => Alpine.store('pool');
    const alerts = () => Alpine.store('alerts').active;
    const t = (key, params) => window.AquaI18n.t(`simple.${key}`, params);
    const isOn = (button) => !!button && window.AquaUI.isActiveStatus(button.status);
    const faultsOfHeaters = () => (alerts().heater_fault?.params?.heaters || []).flatMap((heater) => heater.faults || []);
    // A step with a button of the screen: the text has the same name as the button.
    const press = (label, hint) => ({ text: t('press', { button: label }), hint });

    return {
        // The open help screen: { id, page: 'steps' | 'contact', level, tell, since }, or null.
        help: null,

        // Equipment of a tile that did not change: { id, name, on, busy }.
        failedTile: null,

        // The time, updated only every few seconds, so that an idle screen does almost nothing.
        _now: Date.now(),
        _noFlowSince: null,
        _wasFlowNormal: false,
        _seen: {},
        _timer: null,
        _root: null,

        init() {
            // A button that closes its own screen is not in the page when the next drawing is done.
            this._root = this.$root;
            this._timer = setInterval(() => this._tick(), HELP_TICK_MS);
            this.$watch('_isFlowMissing', () => this._tick());
            this.$watch('$store.alerts.active', () => this._tick());
        },

        destroy() {
            clearInterval(this._timer);
        },

        _tick() {
            this._now = Date.now();
            if (this._isFlowMissing) {
                // A fault from before this page opened does not wait again.
                this._noFlowSince ??= this._now;
                const ts = alerts().chlorinator_warning?.ts;
                if (ts && !this._wasFlowNormal) this._noFlowSince = Math.min(this._noFlowSince, ts * 1000);
            } else {
                this._noFlowSince = null;
                this._wasFlowNormal ||= pool().chlorinatorPresent && pool().pumpState !== 'unknown';
            }

            const ids = this.faults.map((fault) => fault.id);
            this._seen = Object.fromEntries(ids.map((id) => [id, this._seen[id] ?? this._now]));

            if (this.help?.id !== 'flow') return;
            if (!isOn(this._flowPump)) this.help.wasOff = true;
            else if (this.help.wasOff) this.help.restartedAt ??= this._now;
        },

        // ---- Faults ------------------------------------------------------
        /** The app hears nothing from the controller, so a command would be lost. */
        get isControllerSilent() { return 'serial_comms_loss' in alerts(); },

        get canCommand() { return Alpine.store('system').commandsEnabled && !this.isControllerSilent; },

        get _isFlowMissing() {
            return pool().chlorinatorPresent && pool().pumpState === 'running'
                && (pool().chlorinatorHealthFlags.includes('Warning_NoFlow') || pool().chlorinatorHealth === 'Warning_NoFlow');
        },

        get _isSpaTooHot() {
            const celsius = parseFloat(pool()._spaTempRaw?.celsius ?? pool()._spaTempRaw);
            return this.hasSpa && this.spaOn && pool().tempFreshness('spaTemp') === 'live' && celsius > SPA_MAX_C + SPA_ROUNDING_C;
        },

        get _isCommandFailed() {
            return !!(this.job?.finished && this.job.failed) || this._isTileFailed;
        },

        get _isTileFailed() {
            return !!this.failedTile && isOn(pool().buttons.find((b) => b.id === this.failedTile.id)) !== this.failedTile.on;
        },

        /** All faults that are there now, as { id, since }. The most important one is first. */
        get faults() {
            const { state } = Alpine.store('system');
            const heaterFaults = faultsOfHeaters();
            const isOnlyFlow = heaterFaults.length > 0 && heaterFaults.every((fault) => fault === 'PressureSwitch');
            const isPumpOn = pool().pumpState === 'running';
            const found = {
                too_hot: this._isSpaTooHot,
                link: Alpine.store('ws').lost,
                silent: this.isControllerSilent,
                service: state === 'ServiceMode',
                timeout: state === 'TimeoutMode',
                flow: (isPumpOn && heaterFaults.includes('PressureSwitch'))
                    || (this._isFlowMissing && this._noFlowSince !== null && this._now - this._noFlowSince >= FLOW_DELAY_MS),
                heater: 'heater_fault' in alerts() && !isOnlyFlow,
                chlorinator: 'chlorinator_fault' in alerts(),
                device: 'device_lost_comms' in alerts(),
                command: this._isCommandFailed,
                not_warming: 'spa_not_warming' in alerts(),
            };
            const alertOf = { silent: 'serial_comms_loss', service: 'service_mode', timeout: 'timeout_mode', heater: 'heater_fault',
                chlorinator: 'chlorinator_fault', device: 'device_lost_comms', not_warming: 'spa_not_warming' };
            return Object.keys(found).filter((id) => found[id]).map((id) => {
                const ts = alerts()[alertOf[id]]?.ts;
                return { id, since: ts ? ts * 1000 : null };
            });
        },

        // ---- The bar -----------------------------------------------------
        /** { id, level, title, text }, or null. Only a fault has an id, and thus a button. */
        get bar() {
            if (Alpine.store('simple').needsSetup) return null;
            const fault = this.faults[0];
            // An open help screen hides the bar, but not a spa that is dangerous.
            if (this.help && (fault?.id !== 'too_hot' || this.help.id === 'too_hot')) return null;
            if (fault) {
                const { level, title, text, bar } = this._screen(fault.id);
                return { id: fault.id, level, title, text: bar || text };
            }
            const normal = this._normal;
            return normal && { id: null, level: 'info', title: t(`normal_${normal}`), text: t(`normal_${normal}_text`) };
        },

        /** What looks wrong, but is not. */
        get _normal() {
            if (Alpine.store('system').state === 'Starting' && Alpine.store('ws').connected) return 'starting';
            if ('replies_paused' in alerts()) return 'paused';
            const activity = { HeaterCooldown: 'cooldown', SolarHeatHold: 'solar', TemperatureCheck: 'check' }[pool().panelActivity];
            if (activity) return activity;
            if (pool().heaterCooldown) return 'cooldown';
            return Alpine.store('system').freezeProtectionActive ? 'freeze' : null;
        },

        // ---- The help screen ---------------------------------------------
        openHelp(id) {
            const fault = this.faults.find((each) => each.id === id);
            const { level, tell } = this._screen(id);
            this.help = { id, page: 'steps', level, tell, since: fault?.since ?? this._seen[id] ?? Date.now(), wasOff: false, restartedAt: null };
            this._showTop();
        },

        openContact() {
            this.help.page = 'contact';
            this._showTop();
        },

        closeHelp() {
            // The person read about the command, so the equipment itself can show its state again.
            if (this.help?.id === 'command') this.failedTile = null;
            this.help = null;
            this._showTop();
        },

        back() {
            if (this.help.page !== 'contact') return this.closeHelp();
            this.help.page = 'steps';
            this._showTop();
        },

        _showTop() {
            Alpine.nextTick(() => {
                window.scrollTo(0, 0);
                this._root.querySelector('.simple-help-title')?.focus({ preventScroll: true });
            });
        },

        /** The fault of the open screen went away. */
        get isSolved() {
            if (!this.help || this.help.page !== 'steps') return false;
            if (this.help.id === 'water') return this.water.state !== 'attention';
            if (this.help.id !== 'flow') return !this.faults.some((fault) => fault.id === this.help.id);
            // The chlorinator reports nothing useful while the pump is off.
            if (!this.help.wasOff) return !this._isFlowBad;
            return this.help.restartedAt !== null && !this.isFlowChecking && !this._isFlowBad;
        },

        get _isFlowBad() { return this._isFlowMissing || faultsOfHeaters().includes('PressureSwitch'); },

        /** The pump started again some moments ago, so nobody knows if the water moves. */
        get isFlowChecking() {
            return this.help?.id === 'flow' && !!this.help.restartedAt && this._now - this.help.restartedAt < FLOW_CHECK_MS;
        },

        get helpScreen() {
            if (!this.help) return null;
            if (!this.isSolved) return this._screen(this.help.id);
            const own = { too_hot: 'too_hot_solved', flow: 'flow_solved' }[this.help.id];
            return { level: 'good', title: t(own || 'solved'), text: '', steps: [], actions: [this._backAction(true)] };
        },

        _backAction(isMain) { return { label: t('back_to_pool'), isMain, run: () => this.closeHelp() }; },

        _helpAction(label = t('get_help')) { return { label, isMain: false, run: () => this.openContact() }; },

        // ---- What each screen tells ---------------------------------------
        /** { level, title, text, bar?, steps, actions, tell, picture?, gas?, status? } */
        _screen(id) {
            return { level: 'warn', text: '', steps: [], ...this[`_screen_${id}`]() };
        },

        _alertText(condition) {
            const store = Alpine.store('alerts');
            const detail = store.detailText(condition, alerts()[condition]);
            return detail ? window.AquaI18n.t('alert.raised', { label: store.label(condition), detail }) : store.label(condition);
        },

        _screen_too_hot() {
            const limit = window.AquaI18n.formatNumber(pool().displayUnits === 'Fahrenheit' ? 104 : SPA_MAX_C)
                + (pool().displayUnits === 'Fahrenheit' ? '°F' : '°C');
            const label = window.AquaI18n.t('simple.step_heater_off');
            const canStop = isOn(this.spaHeater) && this.canUseSpa;
            return {
                level: 'bad', title: t('too_hot_title'), text: t('too_hot_text', { temperature: pool().spaTemp }),
                steps: [
                    { text: t('too_hot_out') },
                    ...(canStop ? [press(label)] : []),
                    { text: t('too_hot_wait'), hint: t('too_hot_wait_hint', { limit }) }
                ],
                actions: [
                    ...(canStop ? [{ label, isMain: true, run: () => pool().setHeaterMode(this.spaHeater, false) }] : []),
                    this._helpAction(t('too_hot_still'))
                ],
                tell: t('too_hot_tell', { temperature: pool().spaTemp, target: pool()._displayTemp(pool().spaSetpoint) })
            };
        },

        _screen_link() {
            const label = t('try_again');
            return {
                title: t('link_title'), text: t('link_text'),
                steps: [
                    { text: t('wait_two_minutes'), hint: t('link_wait_hint') },
                    this.panelHandler ? { text: t('link_cable') } : { text: t('link_wifi') },
                    { text: t('urgent_off'), hint: t('urgent_off_hint') }
                ],
                actions: [
                    { label, isMain: true, run: () => Alpine.store('ws').connectEquipment() },
                    ...(this.panelHandler ? [{ label: window.AquaI18n.t('wallpanel.setup'), run: () => this.panelHandler.postMessage({ setup: true }) }] : []),
                    this._helpAction(t('still'))
                ],
                tell: t('link_tell')
            };
        },

        _screen_silent() {
            return {
                title: t('silent_title'), text: t('silent_text'),
                steps: [
                    { text: t('wait_two_minutes'), hint: t('silent_wait_hint') },
                    { text: t('urgent_off'), hint: t('urgent_off_hint') }
                ],
                actions: [this._backAction(true), this._helpAction(t('still'))],
                tell: this._alertText('serial_comms_loss')
            };
        },

        _screen_service() { return this._modeScreen('service'); },
        _screen_timeout() { return this._modeScreen('timeout'); },

        _modeScreen(mode) {
            return {
                level: 'info', title: t('service_title'), text: t(`${mode}_text`),
                steps: [
                    { text: t('service_look'), hint: t('service_look_hint') },
                    { text: t('service_nobody'), hint: t(`${mode}_nobody_hint`) }
                ],
                actions: [this._backAction(true), this._helpAction()],
                tell: window.AquaI18n.t(`alert_detail.${mode}_mode`)
            };
        },

        /** The pump of the water that does not move. A pump that this person cannot switch is null. */
        get _flowPump() {
            const pump = pool().hasSeparateEquipment
                ? pool().bodyPump(this.spaOn && pool().bodyPumpState('pool') !== 'running' ? 'spa' : 'pool')
                : this.pump;
            return pump?.controllable && Alpine.store('auth').can('equipment.control.aux', pump.id) ? pump : null;
        },

        _screen_flow() {
            const pump = this._flowPump;
            const off = t('pump_off'), on = t('pump_on');
            const label = isOn(pump) ? off : on;
            const isBusy = !!pump && (pool().isCommandInFlight(pump.id) || (isOn(pump) && pool().heaterCooldown));
            const level = { text: t('flow_level'), hint: t('flow_level_hint') };
            const canSwitch = pump && !this.isFlowChecking;
            let status = '';
            if (this.isFlowChecking) status = t('flow_checking');
            else if (isBusy && isOn(pump)) status = t('flow_stopping');
            return {
                title: t('flow_title'), text: t('flow_text'), bar: t('flow_bar'), picture: true, status,
                // Nobody must reach into the skimmer while the pump pulls water through it.
                steps: pump ? [press(off, t('flow_off_hint')), level, { text: t('flow_basket') }, press(on, t('flow_on_hint'))] : [level],
                actions: [
                    ...(canSwitch ? [{ label, isMain: true, isDisabled: !this.canCommand || isBusy, run: () => pool().toggleButton(pump.id) }] : []),
                    this._helpAction(t('still'))
                ],
                tell: this._isFlowMissing ? t('flow_tell') : this._alertText('heater_fault')
            };
        },

        _screen_heater() {
            const heaters = pool().buttons.filter((b) => String(b.device_type).toLowerCase() === 'heater' && isOn(b));
            const canStop = heaters.length > 0 && this.canCommand && Alpine.store('auth').can('equipment.control.heater');
            const label = t('heater_off');
            const stopAll = async () => {
                for (const heater of heaters) await pool().setHeaterMode(heater, false);
            };
            return {
                title: t('heater_title'), text: t('heater_text'),
                // A heat pump has no gas.
                gas: (alerts().heater_fault?.params?.heaters || []).some((heater) => heater.kind === 'heater'),
                steps: [
                    ...(canStop ? [press(label, t('heater_off_hint'))] : []),
                    { text: t('heater_closed'), hint: t('technician_hint') }
                ],
                actions: [
                    ...(canStop ? [{ label, isMain: true, run: stopAll }] : []),
                    this._helpAction()
                ],
                tell: this._alertText('heater_fault')
            };
        },

        _screen_chlorinator() {
            return {
                title: t('chlorinator_title'), text: t('chlorinator_text'),
                steps: [
                    { text: t('test_water'), hint: t('test_water_hint') },
                    { text: t('chlorinator_closed'), hint: t('technician_hint') }
                ],
                actions: [this._backAction(true), this._helpAction()],
                tell: this._alertText('chlorinator_fault')
            };
        },

        _screen_device() {
            return {
                title: t('device_title'), text: this._alertText('device_lost_comms'), bar: t('device_bar'),
                steps: [
                    { text: t('wait_two_minutes'), hint: t('silent_wait_hint') },
                    { text: t('device_closed'), hint: t('technician_hint') }
                ],
                actions: [this._backAction(true), this._helpAction(t('still'))],
                tell: this._alertText('device_lost_comms')
            };
        },

        _screen_command() {
            const label = t('try_again'), still = t('still');
            const job = this.job?.finished && this.job.failed ? this.job : null;
            const step = job?.steps.find((each) => each.state === 'failed');
            const device = { device: this.failedTile?.name ?? '' };
            const action = step?.label ?? t(this.failedTile?.on ? 'step_device_on' : 'step_device_off', device);
            const isBusy = job ? !!step?.isBusy : !!this.failedTile?.isBusy;
            const isStart = job?.kind === 'start';
            return {
                title: job ? t(isStart ? 'start_failed' : 'stop_failed') : t('device_failed', device),
                text: isBusy ? t('busy_text') : t('command_text', { step: action }),
                steps: [
                    ...(isBusy ? [{ text: t('wait_one_minute') }] : []),
                    { text: t('press_once', { button: label }), hint: isBusy ? '' : t('command_wait_hint') },
                    { text: t(isStart ? 'listen_pump' : 'look_changed'), hint: t(isStart ? 'listen_pump_hint' : 'look_changed_hint', { button: still }) }
                ],
                actions: [
                    { label, isMain: true, isDisabled: job ? !this.canUseSpa : !this.canCommand, run: () => this._tryAgain() },
                    this._helpAction(still)
                ],
                tell: t('command_text', { step: action })
            };
        },

        _screen_not_warming() {
            return {
                title: t('not_warming_title'), text: t('not_warming_text', { minutes: alerts().spa_not_warming?.params?.minutes ?? 30 }),
                steps: [
                    { text: t('not_warming_cover') },
                    { text: t('not_warming_air'), hint: t('not_warming_air_hint') },
                    { text: t('not_warming_wait'), hint: t('not_warming_wait_hint') }
                ],
                actions: [this._backAction(true), this._helpAction(t('still'))],
                tell: this._alertText('spa_not_warming')
            };
        },

        _screen_water() {
            const problems = this.water.problems.join('. ');
            return {
                title: t('water_attention'), text: problems,
                steps: [{ text: t('test_water'), hint: t('test_water_hint') }, { text: t('tell_person') }],
                actions: [this._backAction(true), this._helpAction()],
                tell: problems
            };
        },

        // ---- Equipment that did not change ---------------------------------
        async pressTile(button) {
            const wanted = { id: button.id, name: button.display_label || button.label, on: !isOn(button) };
            this.failedTile = null;
            if (pool().isCommandInFlight(button.id)) return;
            pool().refusedStatus = null;
            await pool().toggleButton(button.id);
            if (['rejected', 'timedout'].includes(pool().getCommandState(button.id))) {
                this.failedTile = { ...wanted, isBusy: pool().refusedStatus === HTTP_CONFLICT };
            }
        },

        _tryAgain() {
            const button = pool().buttons.find((b) => b.id === this.failedTile?.id);
            const isJob = !!this.job?.finished && this.job.failed;
            this.help = null;
            if (isJob) return this.retry();
            if (button) return this.pressTile(button);
        },

        // ---- Who to call ---------------------------------------------------
        get contact() { return Alpine.store('simple').choices.help; },

        /** What the person says on the telephone. */
        get tellDetails() {
            const since = new Date(this.help.since);
            const isToday = since.toDateString() === new Date().toDateString();
            const lines = [t('since', { time: isToday ? window.AquaI18n.formatTime(since) : window.AquaI18n.formatDateTime(since) })];
            if (this.help.restartedAt) lines.push(t('pump_restarted'));
            return lines.join(' ');
        },

        // Only a device that a person holds can make a call. A wall panel shows the number.
        get canCall() {
            return !this.panelHandler && window.matchMedia('(pointer: coarse)').matches && this._number !== '';
        },

        get _number() { return String(this.contact.phone || '').replace(/[^\d+*#]/g, ''); },
        get callUrl() { return `tel:${encodeURIComponent(this._number).replace('%2B', '+')}`; },
        get messageUrl() {
            const text = `${this._screenTitle(this.help.id)}. ${this.help.tell} ${this.tellDetails}`;
            return `sms:${encodeURIComponent(this._number).replace('%2B', '+')}?&body=${encodeURIComponent(text)}`;
        },
        _screenTitle(id) { return this._screen(id).title; }
    };
}
