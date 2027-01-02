/**
 * Pool Store — Equipment state (temperatures, chemistry, buttons, system status)
 *
 * REST API field mapping:
 *   /api/equipment          → temperatures, chemistry, buttons, devices, stats, version
 *                             chemistry = { salt_ppm, orp_mv, ph,
 *                                           chlorinator: { generating_percent, duty_cycle,
 *                                                          pool_setpoint_percent, spa_setpoint_percent,
 *                                                          setpoint_percent, status, health } }
 *   /api/equipment/buttons  → { buttons: [{ id, label, status }] }
 *   /api/equipment/version  → { fields: [{ label, value }], model_number, fw_revision }
 *   /api/version            → { software_version: { name, version, description, homepage }, git_info: { ... } }
 *
 * WebSocket payload mapping:
 *   TemperatureUpdate → { pool_temp, spa_temp, air_temp }  ({celsius, fahrenheit} objects, same shape as REST)
 *   ChemistryUpdate   → { ph, orp, salt_level, chlorinator?, controller? } (numeric values; chlorinator is the
 *                           same object as chemistry.chlorinator below, present when it changed)
 *   SystemStatusChange → serialised IStatus
 *   ButtonStateChange  → { button_id, status, label? }
 *   PumpUpdate         → { device_id, label, rpm, power_watts, flow_gpm, readings_last_updated }
 *                          (variable-speed pumps; every reading is null once the pump stops reporting)
 *   HeaterUpdate       → { device_id, label, heater_running, heater_cooling, heater_faults }
 *                          (heaters that report on the bus; all are null once the heater goes silent)
 *   LightUpdate        → { device_id, label, light_type, brightness_percent?, light_pattern?, light_patterns? }
 *                          (a light has only the fields for what it can do; a value is null while it is not known)
 *   CommandOutcome     → { command_id, description, state, detail, queued_at, sent_at, finished_at }
 */

// How long a terminal command state ('applied'/'rejected'/'blocked'/'timedout')
// stays visible before it auto-clears, and how long an in-flight 'sending'
// command waits before it is considered timed out.
const COMMAND_STATE_CLEAR_MS = 3000;
const COMMAND_SENDING_TIMEOUT_MS = 5000;
// A 200 from a command route means only that a controller ACCEPTED the command. The server then
// follows it to a final state and announces that state in a 'CommandOutcome' event, which carries
// the command_id from the response. Until then the command stays 'sending'. The event can be lost
// (the socket reconnects), so the state is also polled at this interval.
const COMMAND_OUTCOME_POLL_MS = 10000;
// The server always ends a command: at most 5 minutes to send it and 16 minutes to confirm it (the
// panel can let a heater cool down first). This limit only catches a server that restarted or
// became unreachable.
const COMMAND_OUTCOME_TIMEOUT_MS = 22 * 60 * 1000;
// The sentence for each `panel_activity` of the API. A value without a sentence shows nothing.
const PANEL_ACTIVITY_TEXTS = {
    HeaterCooldown: 'dash.heater_cooldown',
    SolarHeatHold: 'dash.solar_heat_hold',
    TemperatureCheck: 'dash.temperature_check'
};
// Outcomes are kept for a short list of commands, because an event can overtake the HTTP response.
const COMMAND_OUTCOMES_KEPT = 32;

// Re-fetch interval when the buttons endpoint reports it is not yet ready.
const BUTTONS_RETRY_MS = 5000;

// After an update of the app, the page reloads when nobody has used it for this time.
const RELOAD_QUIET_MS = 60000;
const RELOAD_CHECK_MS = 1000;
// The values that show their age.
const TEMPERATURES = ['poolTemp', 'spaTemp', 'airTemp'];
let lastInput = -RELOAD_QUIET_MS;
for (const type of ['pointerdown', 'keydown', 'wheel']) {
    window.addEventListener(type, () => { lastInput = performance.now(); }, { capture: true, passive: true });
}

// command_id -> final state, and command_id -> the function that receives it.
const _commandOutcomes = new Map();
const _commandWaiters = new Map();
let _commandAttempts = 0;

// Normalise the several system-status vocabularies (REST 'operational',
// WS SystemStatusChange status_type like 'Normal'/'Initializing', and the
// initial 'unknown') down to one canonical token. The token is compared
// against in templates (e.g. `systemStatus === 'Operational'`); the
// translated display text comes from the systemStatusLabel getter.
function _normaliseSystemStatus(raw) {
    switch (String(raw || '').toLowerCase()) {
        case 'operational':
        case 'normal':
            return 'Operational';
        case 'initializing':
        case 'starting':
            return 'Starting';
        case 'service':
        case 'service_mode':
            return 'Service Mode';
        case '':
        case 'unknown':
            return 'Unknown';
        default:
            return String(raw);
    }
}

// A larger difference between two ticks means that the clock of the device changed.
const CLOCK_JUMP_MS = 30000;

document.addEventListener('alpine:init', () => {
    Alpine.store('pool', {
        // Temperatures hold the RAW wire value ({celsius, fahrenheit} object,
        // or legacy string); the poolTemp/spaTemp/airTemp getters below format
        // for display at read time, so a locale or display-units change
        // re-renders every consumer reactively.
        _poolTempRaw: null,
        _spaTempRaw: null,
        _airTempRaw: null,

        // Server display-units preference ('Celsius' | 'Fahrenheit'), loaded
        // with the initial data and updated when Settings saves it.
        displayUnits: 'Celsius',

        get poolTemp() { return this._displayTemp(this._poolTempRaw); },
        get spaTemp() { return this._displayTemp(this._spaTempRaw); },
        get airTemp() { return this._displayTemp(this._airTempRaw); },

        _displayTemp(raw) {
            if (raw == null) return '--';
            return window.AquaI18n.formatTemperature(raw, this.displayUnits);
        },

        // Setpoints hold the raw wire value too; these getters are the single
        // display path for the ~8 call sites that previously rebuilt
        // "x.x °C" strings inline.
        get poolSetpointDisplay() { return typeof this.poolSetpoint === 'object' ? this._displayTemp(this.poolSetpoint) : this.poolSetpoint; },
        get spaSetpointDisplay() { return typeof this.spaSetpoint === 'object' ? this._displayTemp(this.spaSetpoint) : this.spaSetpoint; },

        poolSetpoint: '--',
        poolSetpoint2: '--',   // POOLSP2 / panel "TEMP2" maintenance setpoint (single-body systems)
        freezeProtect: null,   // the set point of the freeze protection, null until the panel shows it
        poolHeater2Enabled: null,   // POOLHT2 / panel "TEMP2" maintenance heating enabled (read-only)
        spaSetpoint: '--',
        ph: '--',
        orp: '--',
        saltPpm: '--',

        // Settings of a chemistry controller (ChemLink): { orp, ph }, each null until the
        // controller sends it. Null as a whole if there is no controller.
        chemistryController: null,

        // Chlorinator (SWG) state — sourced from the nested chemistry.chlorinator
        // block of /api/equipment. Null/unknown until a chlorinator is discovered.
        chlorinatorPresent: false,
        swgGeneratingPercent: '--',
        swgDutyCycle: '--',
        // Configured output setpoint(s) — distinct from the instantaneous generating %.
        // swgSetpointPercent is the headline target for the active body; pool/spa are the
        // per-body configured values. A setpoint of 0 is valid (treated as known, not '--').
        swgSetpointPercent: '--',
        swgPoolSetpoint: '--',
        swgSpaSetpoint: '--',
        // True while a shown target is still the value remembered from the last run (restored
        // from the server's equipment cache) rather than one read from the panel or just set.
        swgSetpointsCached: false,
        chlorinatorStatus: '--',
        chlorinatorHealth: '--',
        // Every health flag active simultaneously (the wire status byte is a true
        // bitfield, so e.g. low salt and high current can both be active at once).
        // chlorinatorHealth above remains the single worst-of-the-set value.
        chlorinatorHealthFlags: [],

        // The HTTP status of the last command that the server refused. Quick Controls sets it to null.
        refusedStatus: null,
        // WHY the cell is at its current output (backend ChlorinatorGeneratingReason).
        // generating_percent alone is ambiguous: 0% reads as "off or broken" even when the
        // chlorinator is configured, healthy, and simply waiting for the filter pump.
        swgGeneratingReason: '--',

        // Translated display text for the chlorinator health enum name; an
        // unknown value falls back to the raw name with underscores spaced.
        get chlorinatorHealthLabel() {
            const h = this.chlorinatorHealth;
            if (!h || h === '--') return '';
            const key = window.AquaUI.swgHealthKey(h);
            return key ? window.AquaI18n.t(key) : String(h).replace(/_/g, ' ');
        },

        // Translated display text for every active health flag, e.g. for a secondary
        // "also: Low salt, High current" list under the primary health badge.
        get chlorinatorHealthFlagsLabels() {
            return this.chlorinatorHealthFlags.map((h) => {
                const key = window.AquaUI.swgHealthKey(h);
                return key ? window.AquaI18n.t(key) : String(h).replace(/_/g, ' ');
            });
        },

        // Translated one-line explanation of the current output, shown under the SWG
        // reading. Empty while the cell is generating (the number speaks for itself)
        // and for an unrecognised value.
        get chlorinatorReasonLabel() {
            const r = this.swgGeneratingReason;
            if (!r || r === '--' || r === 'Generating') return '';
            const key = window.AquaUI.swgReasonKey(r);
            return key ? window.AquaI18n.t(key) : '';
        },

        // Per-value timestamps for freshness tracking (epoch ms). Temperatures
        // adopt the SERVER's last_updated from /api/equipment; WebSocket updates
        // stamp arrival time (≈ the server's write time on a LAN).
        _timestamps: {},
        // The server's staleness threshold (--temperature-staleness-threshold),
        // synced from /api/equipment so client-side ageing agrees with the
        // server's per-temperature `stale` flags. 600 s mirrors the server default.
        _stalenessThreshold: 600,  // seconds

        // The age of each temperature, { age, stale }. A timer sets it each second, because an old
        // value causes no WebSocket event.
        _ages: {},
        init() {
            // A device can start with the wrong time and correct it later. Then the ages
            // on the screen are wrong until the data loads again.
            const clockOffset = () => Date.now() - performance.now();
            let offset = clockOffset();
            setInterval(() => {
                this._updateAges();
                const current = clockOffset();
                if (Math.abs(current - offset) > CLOCK_JUMP_MS && Alpine.store('ws').connected) {
                    this.fetchInitial();
                }
                offset = current;
            }, 1000);
        },

        buttons: [],
        // Bodies of water from /api/equipment configuration.bodies[]
        // ({ id: 'Pool'|'Spa'|..., label, is_active, ... }). The authoritative
        // source for circulation/spa-mode state — Spa body active == spa mode.
        bodies: [],
        // The panel keeps switched-off equipment on for some minutes, to let the heater cool down.
        heaterCooldown: false,
        panelActivity: null,

        commandStates: {},   // { [buttonId|'setpoint:pool'|'setpoint:spa'|'circulation']: { state, timer } }
        systemStatus: 'Unknown',

        // Translated display text for the canonical systemStatus token; falls
        // back to the raw token for values with no catalog entry.
        get panelClockLabel() {
            const difference = this.panelClockDifference;
            if (difference == null) return '';

            // The panel sends only full minutes, so one minute has no meaning.
            if (Math.abs(difference) <= 1) return window.AquaI18n.t('detail.panel_clock_correct');
            const key = difference > 0 ? 'detail.panel_clock_ahead' : 'detail.panel_clock_behind';
            return window.AquaI18n.t(key, { minutes: Math.abs(difference) });
        },

        get systemStatusLabel() {
            const key = {
                'Operational': 'status.operational',
                'Starting': 'status.starting',
                'Service Mode': 'status.service_mode',
                'Unknown': 'common.unknown',
            }[this.systemStatus];
            return key ? window.AquaI18n.t(key) : this.systemStatus;
        },
        equipmentVersion: [],
        // Minutes that the panel clock is ahead (negative: behind); null when not known.
        panelClockDifference: null,
        softwareVersion: '--',
        gitCommit: '',
        gitDate: '',
        gitUncommitted: false,
        projectName: '',
        projectDescription: '',
        projectHomepage: '',
        lastUpdate: null,
        buttonsLoading: true,

        // ---- Body-of-water / circulation state -------------------------
        _bodyIds() {
            return this.bodies.map(b => String(b.id || '').toLowerCase());
        },

        // A dual-body system has both a Pool and a Spa body. Only then is a
        // circulation (pool<->spa) mode toggle meaningful.
        get hasDualBody() {
            const ids = this._bodyIds();
            return ids.includes('pool') && ids.includes('spa');
        },

        /** True for a "Dual Equipment" panel: the pool and the spa each have a pump, and both can run. */
        get hasSeparateEquipment() {
            return this.hasDualBody && Alpine.store('system').poolConfiguration === 'DualBody_DualEquipment';
        },

        /** The filter pump of the 'pool' or the 'spa', on a panel with separate equipment. */
        bodyPump(body) {
            if (!this.hasSeparateEquipment) return null;
            const label = `${body} pump`;
            return this.buttons.find((b) => String(b.label || '').trim().toLowerCase() === label) || null;
        },

        /** 'running', 'off' or 'unknown': the pump that moves the water of this body. */
        bodyPumpState(body) {
            return this.hasSeparateEquipment ? this._pumpStateOf(this.bodyPump(body)) : this.pumpState;
        },

        /** What the panel does by itself at this moment, or '' if there is nothing to explain. */
        get panelActivityText() {
            const key = PANEL_ACTIVITY_TEXTS[this.panelActivity];
            return key ? window.AquaI18n.t(key) : '';
        },

        // Spa mode is active when the Spa body is the active body of water.
        get spaModeActive() {
            const spa = this.bodies.find(b => String(b.id || '').toLowerCase() === 'spa');
            return !!(spa && spa.is_active);
        },

        async fetchInitial() {
            await Promise.all([
                this._fetchEquipment(),
                this._fetchButtons(),
                this._fetchVersion(),
                this._fetchDisplayUnits()
            ]);
        },

        // Fetch the display-units preference (best-effort: 401/offline keeps
        // the Celsius default; Settings updates it live on save). /api/preferences
        // is prefs.self-gated, but a disabled posture permits everyone — gate on
        // the auth store's can() (one source of truth) so auth-off installs still
        // read their saved units, while an anonymous visitor under an enabled
        // posture skips the request instead of firing a first-paint 401 (D7).
        async _fetchDisplayUnits() {
            const auth = window.Alpine && Alpine.store('auth');
            const reachable = (auth && auth.ready)
                ? auth.can('prefs.self')
                : !!(window.AqualinkAuth && window.AqualinkAuth.token && window.AqualinkAuth.token());
            if (!reachable) { return; }
            try {
                const resp = await fetch('/api/preferences');
                if (!resp.ok) return;
                const p = await resp.json();
                Alpine.store('simple').apply(p.ui && p.ui.simple);
                if (p.temperature_units === 'Celsius' || p.temperature_units === 'Fahrenheit') {
                    this.displayUnits = p.temperature_units;
                }
            } catch (_) { /* keep default */ }
        },

        _touch(field) {
            this._timestamps[field] = Date.now();
            this._updateAges();
        },

        age(field) {
            const ts = this._timestamps[field];
            if (!ts) return null;
            return Math.floor((Date.now() - ts) / 1000);
        },

        // ---- Temperature freshness ---------------------------------------
        // Three states per reading: 'live' (fresh), 'stale' (a real value has
        // outlived the server threshold — kept on screen, visibly aged) and
        // 'none' (nothing to show). Staleness has two flavours: EXPECTED while
        // the pump is off (nightly normal, calm treatment) and UNEXPECTED while
        // it runs (amber; the backend raises temperature_stale in parallel).
        tempHas(field) {
            return this['_' + field + 'Raw'] != null;
        },

        // The page draws again after each change, and a wall panel shows it all day. So keep only the
        // part of each age that a person can see: full minutes, hours or days.
        _updateAges() {
            for (const field of TEMPERATURES) {
                const a = this.age(field);
                const unit = [86400, 3600, 60].find((seconds) => a >= seconds);
                const age = a === null ? null : unit ? Math.floor(a / unit) * unit : 0;
                const stale = a !== null && a > this._stalenessThreshold;
                const last = this._ages[field];
                if (!last || last.age !== age || last.stale !== stale) this._ages[field] = { age, stale };
            }
        },

        tempFreshness(field) {
            if (!this.tempHas(field)) return 'none';
            return this._ages[field]?.stale ? 'stale' : 'live';
        },

        tempStateClass(field) {
            const f = this.tempFreshness(field);
            return { 'is-stale': f === 'stale', 'is-none': f === 'none' };
        },

        // Short localized age ("25m ago") for freshness captions.
        tempAgeLabel(field) {
            const a = this._ages[field]?.age ?? null;
            const t = window.AquaI18n.t;
            if (a === null) return '';
            if (a < 60) return t('time.just_now');
            if (a < 3600) return t('time.minutes_ago', { n: Math.floor(a / 60) });
            if (a < 86400) return t('time.hours_ago', { n: Math.floor(a / 3600) });
            return t('time.days_ago', { n: Math.floor(a / 86400) });
        },

        // "Last reading 25m ago" caption shown in place of the setpoint line.
        tempCaption(field) {
            return window.AquaI18n.t('dash.last_reading', { ago: this.tempAgeLabel(field) });
        },

        // The unexpected flavour: stale while the pump is circulating.
        tempStaleUnexpected(field) {
            return this.tempFreshness(field) === 'stale' && this._pumpStateFor(field) === 'running';
        },

        // Why there is no reading at all (shown under the '--'). Water bodies
        // name the cause when it is knowable; air (pump-independent) and the
        // fresh-boot case fall back to a plain "no reading yet".
        tempReason(field) {
            const t = window.AquaI18n.t;
            if (field === 'poolTemp' || field === 'spaTemp') {
                const pumpState = this._pumpStateFor(field);
                if (pumpState === 'off') return t('dash.not_measuring');
                const isActiveBody = this.hasSeparateEquipment || (field === 'spaTemp') === this.spaModeActive;
                if (pumpState === 'running' && !isActiveBody) return t('dash.not_circulating');
            }
            return t('dash.no_reading');
        },

        _pumpStateFor(field) {
            return this.bodyPumpState(field === 'spaTemp' ? 'spa' : 'pool');
        },

        // Filter-pump run state derived from the buttons list: 'running',
        // 'off', or 'unknown' (buttons not loaded / status not reported). On a panel with separate
        // equipment, it is 'running' if one of the two pumps runs.
        get pumpState() {
            if (this.hasSeparateEquipment) {
                const states = ['pool', 'spa'].map((body) => this._pumpStateOf(this.bodyPump(body)));
                return ['running', 'unknown'].find((state) => states.includes(state)) || 'off';
            }
            const ui = window.AquaUI || {};
            const kws = (ui.DEVICE_KEYWORDS && ui.DEVICE_KEYWORDS.pump) || ['pump', 'filter'];
            const match = ui.labelMatchesKeywords || ((label, ks) => {
                const l = String(label == null ? '' : label).toLowerCase();
                return ks.some(k => l.includes(k));
            });
            return this._pumpStateOf(this.buttons.find(b => b.label && match(b.label, kws)));
        },

        _pumpStateOf(pump) {
            const ui = window.AquaUI || {};
            const isActive = ui.isActiveStatus || ((status) => {
                const s = String(status == null ? '' : status).toLowerCase();
                return s === 'on' || s === 'running' || s === 'heating' || s === 'enabled';
            });
            if (!pump) return 'unknown';
            if (isActive(pump.status)) return 'running';
            const s = String(pump.status || '').toLowerCase();
            return (s === 'off') ? 'off' : 'unknown';
        },

        // Apply the chlorinator (SWG) sub-object. ONE path for both sources of it: the REST
        // fetch (chemistry.chlorinator) and the pushed ChemistryUpdate event, which carries the
        // same object. Without the push, the setpoints/output/health only refreshed on a page
        // load or route change, so a target changed by this app, the panel or iAqualink stayed
        // stale on screen (and Set was disabled for the value the panel no longer held).
        // null means "no chlorinator discovered".
        _applyChlorinator(swg) {
            if (swg == null) {
                this.chlorinatorPresent = false;
                this.swgSetpointsCached = false;
                return;
            }
            this.chlorinatorPresent = true;
            this.swgGeneratingPercent = (swg.generating_percent != null) ? swg.generating_percent : '--';
            this.swgDutyCycle = (swg.duty_cycle != null) ? swg.duty_cycle : '--';
            // Setpoints may legitimately be 0, so test against null only.
            this.swgSetpointPercent = (swg.setpoint_percent != null) ? swg.setpoint_percent : '--';
            this.swgPoolSetpoint = (swg.pool_setpoint_percent != null) ? swg.pool_setpoint_percent : '--';
            this.swgSpaSetpoint = (swg.spa_setpoint_percent != null) ? swg.spa_setpoint_percent : '--';
            this.swgSetpointsCached = (swg.setpoints_cached === true);
            this.chlorinatorStatus = swg.status || '--';
            this.chlorinatorHealth = swg.health || '--';
            this._setIfChanged('chlorinatorHealthFlags', Array.isArray(swg.health_flags) ? swg.health_flags : []);
            this.swgGeneratingReason = swg.generating_reason || '--';
        },

        // The same data in a new object makes Alpine create the cards again, which is slow on a small device.
        _setIfChanged(field, value) {
            if (JSON.stringify(this[field]) !== JSON.stringify(value)) this[field] = value;
        },

        async _fetchEquipment() {
            try {
                const resp = await fetch('/api/equipment');
                const data = await resp.json();
                if (!data || Object.keys(data).length === 0) return;
                if (resp.ok) this.lastUpdate = new Date();

                // Temperatures — store the raw wire values; display formatting
                // happens in the poolTemp/spaTemp/airTemp getters.
                if (data.temperatures) {
                    this._poolTempRaw = data.temperatures.pool ?? this._poolTempRaw;
                    this._spaTempRaw = data.temperatures.spa ?? this._spaTempRaw;
                    this._airTempRaw = data.temperatures.air ?? this._airTempRaw;
                    if (data.temperatures.pool_setpoint) this.poolSetpoint = data.temperatures.pool_setpoint;
                    this.poolSetpoint2 = data.temperatures.pool_setpoint_2 ?? '--';
                    this.freezeProtect = data.temperatures.freeze_protect ?? null;
                    if (data.temperatures.pool_heater_2_enabled != null) this.poolHeater2Enabled = data.temperatures.pool_heater_2_enabled;
                    if (data.temperatures.spa_setpoint) this.spaSetpoint = data.temperatures.spa_setpoint;

                    // Server-authoritative freshness: adopt each reading's
                    // last_updated (epoch seconds) and the server's staleness
                    // threshold so client-side ageing agrees with the server's
                    // per-temperature `stale` flags.
                    if (data.temperatures.staleness_threshold_seconds != null) this._stalenessThreshold = data.temperatures.staleness_threshold_seconds;
                    if (data.temperatures.pool?.last_updated != null) this._timestamps.poolTemp = data.temperatures.pool.last_updated * 1000;
                    if (data.temperatures.spa?.last_updated != null) this._timestamps.spaTemp = data.temperatures.spa.last_updated * 1000;
                    if (data.temperatures.air?.last_updated != null) this._timestamps.airTemp = data.temperatures.air.last_updated * 1000;
                    this._updateAges();
                }

                // Chemistry — nested structure: { salt_ppm, orp_mv, ph,
                // chlorinator: { generating_percent, duty_cycle, status, health } }.
                // ORP/pH are null when no sensor is present (placeholders today);
                // a value of 0 is also treated as unknown. The chlorinator block
                // is null until a SWG is discovered on the wire.
                if (data.chemistry) {
                    if (data.chemistry.ph != null && data.chemistry.ph !== '' && data.chemistry.ph !== 0) this.ph = data.chemistry.ph;
                    if (data.chemistry.orp_mv != null && data.chemistry.orp_mv !== '' && data.chemistry.orp_mv !== 0) this.orp = data.chemistry.orp_mv;
                    if (data.chemistry.salt_ppm != null && data.chemistry.salt_ppm !== '' && data.chemistry.salt_ppm !== 0) this.saltPpm = data.chemistry.salt_ppm;

                    this._applyChlorinator(data.chemistry.chlorinator);
                    this._setIfChanged('chemistryController', data.chemistry.controller ?? null);
                }

                // Equipment version — use generic fields array if available
                if (data.version) {
                    this.panelClockDifference = data.version.clock_difference_minutes ?? null;

                    if (Array.isArray(data.version.fields) && data.version.fields.length > 0) {
                        this._setIfChanged('equipmentVersion', data.version.fields.filter(f => f.value));
                    } else {
                        // Back-compat: build fields from flat keys
                        const fields = [];
                        if (data.version.model_number) fields.push({ label: window.AquaI18n.t('about.model'), value: data.version.model_number });
                        if (data.version.fw_revision) fields.push({ label: window.AquaI18n.t('about.revision'), value: data.version.fw_revision });
                        this._setIfChanged('equipmentVersion', fields);
                    }
                }

                // Seed diagnostics stats from initial load
                if (data.stats) {
                    Alpine.store('stats').handleEvent({
                        type: 'StatisticsUpdate',
                        payload: data.stats
                    });
                }

                this.systemStatus = _normaliseSystemStatus('operational');

                // Bodies of water — authoritative circulation/spa-mode state.
                if (data.configuration && Array.isArray(data.configuration.bodies)) {
                    this._setIfChanged('bodies', data.configuration.bodies);
                }
                this.heaterCooldown = data.configuration?.heater_cooldown === true;
                this.panelActivity = data.configuration?.panel_activity ?? null;

                // Update system store if pool configuration is known
                if (data.configuration && data.configuration.pool_configuration &&
                    data.configuration.pool_configuration !== 'Unknown') {
                    const sys = Alpine.store('system');
                    sys.markReadyIfStarting();
                    sys.poolConfiguration = data.configuration.pool_configuration;
                }
            } catch (e) {
                console.error('Failed to fetch equipment:', e);
                // Without a connection, the banner gives the reason, and this repeats regularly.
                if (!Alpine.store('ws').lost) {
                    Alpine.store('toast').show(window.AquaI18n.t('toast.load_equipment_failed'), 'error');
                }
            }
        },

        async _fetchButtons() {
            // Keep the present controls on the screen during an update.
            this.buttonsLoading = this.buttons.length === 0;
            try {
                const resp = await fetch('/api/equipment/buttons');
                const data = await resp.json();
                if (data && Array.isArray(data.buttons)) {
                    this._setIfChanged('buttons', data.buttons);
                } else if (data && data.buttons === null) {
                    setTimeout(() => this._fetchButtons(), BUTTONS_RETRY_MS);
                    return;
                }
            } catch (e) {
                console.error('Failed to fetch buttons:', e);
                Alpine.store('toast').show(window.AquaI18n.t('toast.load_controls_failed'), 'error');
            }
            this.buttonsLoading = false;
        },

        async _fetchVersion() {
            try {
                const resp = await fetch('/api/version');
                const data = await resp.json();
                if (data.software_version) {
                    this.softwareVersion = data.software_version.version || '--';
                    this.projectName = data.software_version.name || '';
                    this.projectDescription = data.software_version.description || '';
                    this.projectHomepage = data.software_version.homepage || '';
                }
                if (data.git_info) {
                    this.gitCommit = data.git_info.commit_sha1 || '';
                    this.gitDate = data.git_info.commit_date || '';
                    this.gitUncommitted = data.git_info.uncommitted_changes || false;
                }
                this._reloadAfterUpdate(`${this.softwareVersion} ${this.gitCommit}`);
                // Forward server timing to system store
                const sys = Alpine.store('system');
                if (data.server_start_time) sys.serverStartTime = data.server_start_time;
                if (data.uptime_seconds != null) sys.uptimeSeconds = data.uptime_seconds;
            } catch (e) {
                console.error('Failed to fetch version:', e);
                Alpine.store('toast').show(window.AquaI18n.t('toast.load_version_failed'), 'warn');
            }
        },

        // The app can get an update while this page is open, for example in Home Assistant. The page
        // then has the scripts of the old version, so reload it, but not while a person enters data.
        _reloadAfterUpdate(version) {
            this._pageVersion ??= version;
            if (version === this._pageVersion || this._reloadTimer) { return; }
            this._reloadTimer = setInterval(() => {
                if (performance.now() - lastInput < RELOAD_QUIET_MS) { return; }
                clearInterval(this._reloadTimer);
                window.location.reload();
            }, RELOAD_CHECK_MS);
        },

        handleEvent(msg) {
            if (!msg || !msg.type) return;
            this.lastUpdate = new Date();

            switch (msg.type) {
                case 'TemperatureUpdate':
                    if (msg.payload) {
                        if (msg.payload.pool_temp != null) { this._poolTempRaw = msg.payload.pool_temp; this._touch('poolTemp'); }
                        if (msg.payload.spa_temp != null) { this._spaTempRaw = msg.payload.spa_temp; this._touch('spaTemp'); }
                        if (msg.payload.air_temp != null) { this._airTempRaw = msg.payload.air_temp; this._touch('airTemp'); }
                        if (msg.payload.pool_setpoint != null) this.poolSetpoint = msg.payload.pool_setpoint;
                        if (msg.payload.pool_setpoint_2 != null) this.poolSetpoint2 = msg.payload.pool_setpoint_2;
                        if (msg.payload.pool_heater_2_enabled != null) this.poolHeater2Enabled = msg.payload.pool_heater_2_enabled;
                        if (msg.payload.spa_setpoint != null) this.spaSetpoint = msg.payload.spa_setpoint;
                    }
                    break;

                case 'ChemistryUpdate':
                    if (msg.payload) {
                        if (msg.payload.ph != null && msg.payload.ph !== 0) { this.ph = msg.payload.ph; this._touch('ph'); }
                        if (msg.payload.orp != null && msg.payload.orp !== 0) { this.orp = msg.payload.orp; this._touch('orp'); }
                        if (msg.payload.salt_level != null && msg.payload.salt_level !== 0) { this.saltPpm = msg.payload.salt_level; this._touch('saltPpm'); }
                        // The chlorinator object rides on the same event when it changed. Key
                        // PRESENCE (not truthiness) is the signal: an explicit null means the
                        // chlorinator is gone and must clear it.
                        if (Object.prototype.hasOwnProperty.call(msg.payload, 'chlorinator')) { this._applyChlorinator(msg.payload.chlorinator); }
                        if ('controller' in msg.payload) { this.chemistryController = msg.payload.controller; }
                    }
                    break;

                case 'SystemStateUpdate':
                    // The app now knows the pool, and did not when the page loaded.
                    if (this.bodies.length === 0 && msg.payload?.pool_configuration !== 'Unknown') {
                        this._fetchEquipment();
                        this._fetchButtons();
                    }
                    break;

                case 'SystemStatusChange': {
                    const statusType = msg.payload?.status_type;
                    this.systemStatus = _normaliseSystemStatus(statusType);
                    if (statusType === 'Normal' && this.buttons.length === 0) {
                        this._fetchButtons();
                    }
                    break;
                }

                case 'CirculationUpdate':
                    this.heaterCooldown = msg.payload?.heater_cooldown === true;
                    this.panelActivity = msg.payload?.panel_activity ?? null;
                    // Live circulation/active-body change. Merge the per-body active
                    // state into bodies[] (the source of truth for spaModeActive) by id;
                    // append any body we have not seen yet. Reassign the array so Alpine
                    // re-evaluates hasDualBody / spaModeActive.
                    if (Array.isArray(msg.payload?.bodies)) {
                        const next = this.bodies.map(b => ({ ...b }));
                        for (const upd of msg.payload.bodies) {
                            const idLc = String(upd.id || '').toLowerCase();
                            const existing = next.find(b => String(b.id || '').toLowerCase() === idLc);
                            if (existing) {
                                existing.is_active = !!upd.is_active;
                            } else {
                                next.push({ id: upd.id, is_active: !!upd.is_active });
                            }
                        }
                        this.bodies = next;
                    }
                    break;

                case 'PumpUpdate':
                case 'HeaterUpdate':
                case 'LightUpdate':
                    // Readings only: this never resolves an in-flight command, which waits
                    // for the device's ButtonStateChange.
                    if (msg.payload?.device_id != null) {
                        const { device_id, label, ...readings } = msg.payload;
                        const idx = this.buttons.findIndex(b => b.id === device_id);
                        if (idx !== -1) {
                            this.buttons[idx] = { ...this.buttons[idx], ...readings };
                        } else {
                            this._fetchButtons();
                        }
                    }
                    break;

                case 'ButtonStateChange':
                    if (msg.payload?.button_id != null) {
                        const idx = this.buttons.findIndex(b => b.id === msg.payload.button_id);
                        if (idx !== -1) {
                            const updates = { status: msg.payload.status };
                            if (msg.payload.label) updates.label = msg.payload.label;
                            this.buttons[idx] = { ...this.buttons[idx], ...updates };
                        } else {
                            // New button discovered — re-fetch to get full data (device_type, etc.)
                            this._fetchButtons();
                        }
                    }
                    break;

                case 'CommandOutcome':
                    if (msg.payload?.command_id) { this._settleCommand(msg.payload); }
                    break;
            }
        },

        // Resolves with the final state of an accepted command: 'Applied', 'Unconfirmed' or 'Failed'.
        // Never rejects; a command that can no longer be followed is 'Unconfirmed'.
        awaitCommandOutcome(commandId) {
            const known = _commandOutcomes.get(commandId);
            if (!commandId || known) { return Promise.resolve(known || 'Unconfirmed'); }
            // The server can answer a repeated request with the id of the first command.
            const waiting = _commandWaiters.get(commandId);
            if (waiting) { return waiting.promise; }

            let settle;
            const promise = new Promise((resolve) => {
                const startedAt = Date.now();
                const poll = setInterval(async () => {
                    if (Date.now() - startedAt >= COMMAND_OUTCOME_TIMEOUT_MS) {
                        this._settleCommand({ command_id: commandId, state: 'Unconfirmed' });
                        return;
                    }
                    try {
                        const resp = await fetch(`/api/equipment/commands/${encodeURIComponent(commandId)}`);
                        if (resp.ok) {
                            this._settleCommand(await resp.json());
                        } else if (resp.status === 404) {
                            // The server restarted, so it no longer knows the command.
                            this._settleCommand({ command_id: commandId, state: 'Unconfirmed' });
                        }
                    } catch (_) { /* unreachable: try again at the next interval */ }
                }, COMMAND_OUTCOME_POLL_MS);

                settle = (state) => { clearInterval(poll); resolve(state); };
            });
            _commandWaiters.set(commandId, { promise, settle });
            return promise;
        },

        _settleCommand(command) {
            if (command.state === 'Queued') return;

            _commandOutcomes.set(command.command_id, command.state);
            if (_commandOutcomes.size > COMMAND_OUTCOMES_KEPT) {
                _commandOutcomes.delete(_commandOutcomes.keys().next().value);
            }

            const waiting = _commandWaiters.get(command.command_id);
            _commandWaiters.delete(command.command_id);
            waiting?.settle(command.state);
        },

        // Hold `key` as 'sending' until the outcome of the accepted command is known, then show it.
        // Resolves with that outcome, or with null when a newer command took over the key.
        async _followCommand(key, commandId) {
            this._setCommandState(key, 'sending', null);
            const attempt = ++_commandAttempts;
            this.commandStates[key].attempt = attempt;

            const outcome = await this.awaitCommandOutcome(commandId);
            if (this.commandStates[key]?.attempt !== attempt) return null;

            if (outcome === 'Applied') {
                this._setCommandState(key, 'applied');
            } else if (outcome === 'Failed') {
                this._setCommandState(key, 'rejected');
                Alpine.store('toast').show(window.AquaI18n.t('toast.command_not_sent'), 'error');
            } else {
                this._setCommandState(key, 'timedout');
                Alpine.store('toast').show(window.AquaI18n.t('toast.command_timeout'), 'warn');
            }
            return outcome;
        },

        // Clear a command state after COMMAND_STATE_CLEAR_MS and notify Alpine.
        _scheduleClear(key) {
            return setTimeout(() => this._clearCommandState(key), COMMAND_STATE_CLEAR_MS);
        },

        _clearCommandState(key) {
            const { [key]: _removed, ...rest } = this.commandStates;
            this.commandStates = rest;
        },

        _setCommandState(key, state, sendingTimeoutMs = COMMAND_SENDING_TIMEOUT_MS) {
            const prev = this.commandStates[key];
            if (prev?.timer) clearTimeout(prev.timer);

            let timer;
            if (state === 'sending') {
                // No HTTP response by the timeout: surface a distinct 'timedout' state (then
                // auto-clear it). A null timeout means _followCommand ends the state instead.
                timer = (sendingTimeoutMs === null) ? null : setTimeout(() => {
                    if (this.commandStates[key]?.state === 'sending') {
                        console.warn(`Command '${key}' timed out after ${sendingTimeoutMs}ms`);
                        Alpine.store('toast').show(window.AquaI18n.t('toast.command_timeout'), 'warn');
                        this.commandStates = { ...this.commandStates, [key]: { state: 'timedout', timer: this._scheduleClear(key) } };
                    }
                }, sendingTimeoutMs);
            } else {
                // Terminal state ('applied'/'rejected'/'blocked'/'timedout'): auto-clear.
                timer = this._scheduleClear(key);
            }

            this.commandStates = { ...this.commandStates, [key]: { state, timer } };
        },

        getCommandState(key) {
            return this.commandStates[key]?.state || null;
        },

        // Must a new request for `key` wait for the one in progress? Not during a heater cooldown,
        // which takes minutes: the first command can also be lost, so permit another try.
        isCommandInFlight(key) {
            if (this.getCommandState(key) !== 'sending') return false;
            const isPump = String(this.buttons.find((b) => b.id === key)?.device_type).toLowerCase() === 'pump';
            return !(this.heaterCooldown && (isPump || key === 'circulation'));
        },

        /**
         * True if the panel itself uses Celsius. It reports whole degrees in its own unit, so a value
         * that is whole in Celsius but not in Fahrenheit can come only from a panel with Celsius.
         */
        get _panelUsesCelsius() {
            const isWhole = (value) => Math.abs(value - Math.round(value)) < 0.05;
            return [this.poolSetpoint, this.spaSetpoint, this._poolTempRaw, this._spaTempRaw, this._airTempRaw]
                .some((value) => typeof value?.celsius === 'number' && isWhole(value.celsius) && !isWhole(value.celsius * 9 / 5 + 32));
        },

        /**
         * One press of a stepper is one degree in the unit that the user sees. A panel with Celsius
         * takes only whole degrees Celsius, so there a press is always 1 °C, or it could do nothing.
         */
        _steppedCelsius(celsius, delta) {
            if (this.displayUnits !== 'Fahrenheit' || this._panelUsesCelsius) return Math.round(celsius + delta);
            return (Math.round(celsius * 9 / 5 + 32) + delta - 32) * 5 / 9;
        },

        async adjustSetpoint(target, delta) {
            const key = `setpoint:${target}`;
            if (!Alpine.store('system').commandsEnabled) {
                this._setCommandState(key, 'blocked');
                return;
            }

            try {
                const current = target === 'pool' ? this.poolSetpoint : this.spaSetpoint;
                const currentCelsius = typeof current === 'object' ? current.celsius : parseFloat(current);
                if (isNaN(currentCelsius)) return;
                const newTemp = this._steppedCelsius(currentCelsius, delta);
                const body = {};
                body[target] = newTemp;

                this._setCommandState(key, 'sending');

                const resp = await fetch('/api/equipment/setpoints', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(body)
                });

                if (!resp.ok) {
                    const reason = await this._readErrorReason(resp);
                    // A rejected command is an expected operational outcome (e.g.
                    // controller not ready), not a UI fault — warn, don't error.
                    console.warn(`Setpoint change rejected (HTTP ${resp.status}):`, reason);
                    this._setCommandState(key, 'rejected');
                    Alpine.store('toast').show(window.AquaI18n.t('toast.setpoint_failed_reason', { reason }), 'error');
                    return;
                }

                // Accepted, not yet applied. Show the requested value while the command is
                // followed, so that the next press of the stepper starts from it.
                let data = null;
                try { data = await resp.json(); } catch (_) { /* tolerate empty/non-JSON body */ }
                const targetResult = data?.[target];
                if (targetResult?.status === 'success') {
                    // Prefer the server's celsius value. The old Fahrenheit value is not correct any more.
                    const applied = targetResult.celsius != null ? targetResult.celsius : newTemp;
                    if (target === 'pool' && typeof this.poolSetpoint === 'object') {
                        this.poolSetpoint = { ...this.poolSetpoint, celsius: applied, fahrenheit: null };
                    } else if (target === 'spa' && typeof this.spaSetpoint === 'object') {
                        this.spaSetpoint = { ...this.spaSetpoint, celsius: applied, fahrenheit: null };
                    }
                    const outcome = await this._followCommand(key, targetResult.command_id);
                    if (outcome === 'Failed' || outcome === 'Unconfirmed') {
                        // Go back to the setpoint that the panel last reported.
                        await this._fetchEquipment();
                    }
                } else {
                    console.warn(`Setpoint change for '${target}' was not applied:`, targetResult);
                    this._setCommandState(key, 'rejected');
                    Alpine.store('toast').show(window.AquaI18n.t('toast.setpoint_not_applied'), 'error');
                }
            } catch (e) {
                console.error('Failed to adjust setpoint:', e);
                this._setCommandState(key, 'rejected');
                Alpine.store('toast').show(window.AquaI18n.t('toast.setpoint_failed_conn'), 'error');
            }
        },

        // Best-effort extraction of a human-readable failure reason from a
        // non-ok response. Structured errors ({error, code, params} —
        // docs/i18n.md) translate via the error.<code> catalog entry; legacy
        // JSON {error|message} or plain text pass through, falling back to
        // the HTTP status text.
        async _readErrorReason(resp) {
            this.refusedStatus = resp.status;
            try {
                const text = await resp.text();
                if (text) {
                    try {
                        const j = JSON.parse(text);
                        const translated = window.AquaI18n.apiError(j, null);
                        if (translated) return String(translated);
                    } catch (_) { /* not JSON — use raw text */ }
                    return text;
                }
            } catch (_) { /* body unreadable */ }
            return resp.statusText || `HTTP ${resp.status}`;
        },

        async toggleButton(id) {
            // A second click landing while the first is still in flight (before the panel's
            // menu-walk lands and the authoritative ButtonStateChange arrives) would previously
            // race the OneTouch/IAQ "one goal at a time" gate and surface a confusing rejection.
            // No-op it here instead — mirrors the equivalent guard on the chlorinator tile.
            if (this.isCommandInFlight(id)) { return; }
            if (!Alpine.store('system').commandsEnabled) {
                this._setCommandState(id, 'blocked');
                return;
            }

            try {
                this._setCommandState(id, 'sending');

                const resp = await fetch(`/api/equipment/buttons/${id}`, { method: 'POST' });

                if (!resp.ok) {
                    const reason = await this._readErrorReason(resp);
                    // A rejected command is an expected operational outcome (e.g.
                    // controller not ready), not a UI fault — warn, don't error.
                    console.warn(`Command for button '${id}' rejected (HTTP ${resp.status}):`, reason);
                    this._setCommandState(id, 'rejected');
                    Alpine.store('toast').show(window.AquaI18n.t('toast.command_failed_reason', { reason }), 'error');
                    return;
                }

                // The body's status is the state BEFORE the toggle, so it is not shown.
                const accepted = await resp.json();
                await this._followCommand(id, accepted.command_id);
            } catch (e) {
                console.error('Failed to toggle button:', e);
                this._setCommandState(id, 'rejected');
                Alpine.store('toast').show(window.AquaI18n.t('toast.command_failed_conn'), 'error');
            }
        },

        /** Set `{ brightness_percent }` or `{ light_pattern }` of a light. The panel confirms it later. */
        async setLight(id, value) {
            if (this.isCommandInFlight(id)) { return; }
            if (!Alpine.store('system').commandsEnabled) {
                this._setCommandState(id, 'blocked');
                return;
            }

            try {
                this._setCommandState(id, 'sending');
                const resp = await fetch(`/api/equipment/lights/${encodeURIComponent(id)}`, {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(value)
                });
                if (!resp.ok) {
                    const reason = await this._readErrorReason(resp);
                    console.warn(`Light command for '${id}' rejected (HTTP ${resp.status}):`, reason);
                    this._setCommandState(id, 'rejected');
                    Alpine.store('toast').show(window.AquaI18n.t('toast.command_failed_reason', { reason }), 'error');
                    return;
                }
                await this._followCommand(id, (await resp.json()).command_id);
            } catch (e) {
                console.error('Failed to set the light:', e);
                this._setCommandState(id, 'rejected');
                Alpine.store('toast').show(window.AquaI18n.t('toast.command_failed_conn'), 'error');
            }
        },

        /** Switch the pump of one body on or off. The API only offers a toggle, so compare first. */
        async setBodyPump(body, enable) {
            const pump = this.bodyPump(body);
            if (!pump || this.bodyPumpState(body) === (enable ? 'running' : 'off')) { return; }
            if (this.bodyPumpState(body) === 'unknown') {
                // A toggle could switch the pump the wrong way.
                this._setCommandState(pump.id, 'blocked');
                return;
            }
            await this.toggleButton(pump.id);
        },

        // Toggle the circulation mode between pool (enable=false) and spa
        // (enable=true) via SetCirculationMode. Mirrors toggleButton: no optimistic apply.
        async toggleSpaMode(enable) {
            const key = 'circulation';
            // See toggleButton: a second request landing while the first is still applying
            // would previously race the controller's "one goal at a time" gate.
            if (this.isCommandInFlight(key)) { return; }
            if (!Alpine.store('system').commandsEnabled) {
                this._setCommandState(key, 'blocked');
                return;
            }

            try {
                this._setCommandState(key, 'sending');

                const resp = await fetch('/api/equipment/circulation', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ mode: enable ? 'spa' : 'pool' })
                });

                if (!resp.ok) {
                    const reason = await this._readErrorReason(resp);
                    console.warn(`Spa mode change rejected (HTTP ${resp.status}):`, reason);
                    this._setCommandState(key, 'rejected');
                    Alpine.store('toast').show(window.AquaI18n.t('toast.spa_mode_failed_reason', { reason }), 'error');
                    return;
                }

                const accepted = await resp.json();
                if (await this._followCommand(key, accepted.command_id)) {
                    await this._fetchEquipment();
                }
            } catch (e) {
                console.error('Failed to toggle spa mode:', e);
                this._setCommandState(key, 'rejected');
                Alpine.store('toast').show(window.AquaI18n.t('toast.spa_mode_failed_conn'), 'error');
            }
        },

        // Map a heater button to its body-of-water keyword for /api/equipment/heater.
        // Checked solar-first so "Solar Heat" is not mis-classified by a 'pool'/'spa'
        // substring. Returns null for an unrecognised heater label.
        _heaterBodyFor(button) {
            const label = String(button.label || '').toLowerCase();
            if (label.includes('solar')) return 'solar';
            if (label.includes('spa')) return 'spa';
            if (label.includes('pool')) return 'pool';
            return null;
        },

        // Enable/disable a heater via SetHeaterMode (the validated heater path),
        // instead of the generic DeviceActuator button toggle. Mirrors toggleButton (no
        // optimistic apply). Falls back to the generic button toggle for an unrecognised
        // heater body.
        async setHeaterMode(button, enable) {
            const id = button.id;
            // See toggleButton: a second request landing while the first is still applying
            // would previously race the controller's "one goal at a time" gate.
            if (this.commandStates[id]?.state === 'sending') { return; }
            if (!Alpine.store('system').commandsEnabled) {
                this._setCommandState(id, 'blocked');
                return;
            }

            const body = this._heaterBodyFor(button);
            if (!body) {
                console.warn(`Unrecognised heater body for '${button.label}'; using generic button toggle`);
                return this.toggleButton(id);
            }

            try {
                this._setCommandState(id, 'sending');

                const resp = await fetch('/api/equipment/heater', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ body, enable })
                });

                if (!resp.ok) {
                    const reason = await this._readErrorReason(resp);
                    console.warn(`Heater command for '${button.label}' rejected (HTTP ${resp.status}):`, reason);
                    this._setCommandState(id, 'rejected');
                    Alpine.store('toast').show(window.AquaI18n.t('toast.heater_failed_reason', { reason }), 'error');
                    return;
                }

                const accepted = await resp.json();
                await this._followCommand(id, accepted.command_id);
            } catch (e) {
                console.error('Failed to set heater mode:', e);
                this._setCommandState(id, 'rejected');
                Alpine.store('toast').show(window.AquaI18n.t('toast.heater_failed_conn'), 'error');
            }
        }
    });
});
