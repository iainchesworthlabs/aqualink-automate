/**
 * Schedules View — unified time-based automation.
 *
 * Shows two complementary schedule sources on one surface:
 *   - App schedules  (/api/schedules)            — point actions the app fires; editable.
 *   - Controller schedules (/api/controller/...)  — the controller's own built-in
 *                                                   on→off programs, changed through a
 *                                                   panel's menus, so slowly.
 *
 * Both are merged into one model and rendered two ways: a chronological list
 * (the editing surface) and a read-only 24-hour timeline "day view" for
 * comprehension. Overlaps where an app action contradicts a controller program
 * are flagged as conflicts. Mutating controls are disabled in monitor-only mode.
 */

// Labels resolve through the i18n catalog at render time (see the `days` /
// `actionTypes` getters below) so a locale switch re-renders them.
const SCHED_DAYS = [
    { bit: 0, labelKey: 'day.mon' },
    { bit: 1, labelKey: 'day.tue' },
    { bit: 2, labelKey: 'day.wed' },
    { bit: 3, labelKey: 'day.thu' },
    { bit: 4, labelKey: 'day.fri' },
    { bit: 5, labelKey: 'day.sat' },
    { bit: 6, labelKey: 'day.sun' },
];

const SCHED_ACTION_TYPES = [
    { value: 'button_on', labelKey: 'sched_action.button_on' },
    { value: 'button_off', labelKey: 'sched_action.button_off' },
    { value: 'button_toggle', labelKey: 'sched_action.button_toggle' },
    { value: 'pool_setpoint', labelKey: 'sched_action.pool_setpoint' },
    { value: 'spa_setpoint', labelKey: 'sched_action.spa_setpoint' },
    { value: 'chlorinator_percent', labelKey: 'sched_action.chlorinator_percent' },
    { value: 'spa_chlorinator_percent', labelKey: 'sched_action.spa_chlorinator_percent' },
    { value: 'chlorinator_boost_on', labelKey: 'sched_action.chlorinator_boost_on' },
    { value: 'chlorinator_boost_off', labelKey: 'sched_action.chlorinator_boost_off' },
    { value: 'heater_on', labelKey: 'sched_action.heater_on' },
    { value: 'heater_off', labelKey: 'sched_action.heater_off' },
    { value: 'circulation_mode', labelKey: 'sched_action.circulation_mode' },
];

const SCHED_HEATERS = [
    { value: 'pool', labelKey: 'sched_heater.pool' },
    { value: 'spa', labelKey: 'sched_heater.spa' },
    { value: 'solar', labelKey: 'sched_heater.solar' },
];

const SCHED_MAX_ACTIONS = 10;

function _schedDefaultAction() {
    return { type: 'button_toggle', target: '', target_id: '', value: 0 };
}

// The actions of a schedule in the order they are sent: "actions" for a scene,
// otherwise the single "action".
function _schedActions(s) {
    return Array.isArray(s.actions) ? s.actions : [s.action || {}];
}

const SCHED_TRIGGER_TYPES = [
    { value: 'weekly', labelKey: 'sched_trigger.weekly' },
    { value: 'once', labelKey: 'sched_trigger.once' },
    { value: 'sun', labelKey: 'sched_trigger.sun' },
    { value: 'threshold', labelKey: 'sched_trigger.threshold' },
];

const SCHED_SUN_EVENTS = [
    { value: 'sunrise', labelKey: 'sched_trigger.sunrise' },
    { value: 'sunset', labelKey: 'sched_trigger.sunset' },
];

const SCHED_READINGS = [
    { value: 'air_temp', labelKey: 'sched_reading.air_temp' },
    { value: 'pool_temp', labelKey: 'sched_reading.pool_temp' },
    { value: 'spa_temp', labelKey: 'sched_reading.spa_temp' },
    { value: 'salt', labelKey: 'sched_reading.salt' },
];

const SCHED_MAX_CONDITIONS = 8;

// The unit a temperature is entered in: the display-units preference ('C' | 'F').
function _schedTempUnit() {
    return Alpine.store('pool').displayUnits === 'Fahrenheit' ? 'F' : 'C';
}

function _schedDefaultCondition() {
    const unit = _schedTempUnit();
    return { reading: 'air_temp', op: 'above', value: unit === 'F' ? 68 : 20, unit };
}
// The day selections a controller program can hold; it cannot combine days freely.
const SCHED_PROGRAM_DAYS = [
    { mask: 0x7f, labelKey: 'sched.every_day' },
    { mask: 0x1f, labelKey: 'sched.weekdays' },
    { mask: 0x60, labelKey: 'sched.weekends' },
    ...SCHED_DAYS.map((d) => ({ mask: 1 << d.bit, labelKey: d.labelKey })),
];

function _schedDefaultProgram() {
    return { target: '', on: '08:00', off: '17:00', days: 0x7f, filtrationRun: false };
}

// A controller gives a program no identity beyond its fields, so compare those.
function _schedSameProgram(c, p) {
    return (c.target || '').toLowerCase() === p.target.toLowerCase()
        && c.on_local === p.on_local && c.off_local === p.off_local && c.days_of_week === p.days_of_week;
}

// How long to watch for the result of a panel request: a panel walks its menus one key at a time.
const SCHED_PANEL_POLL_MS = 3000;
const SCHED_PANEL_POLLS = 40;

function _schedDefaultForm() {
    return {
        name: '', enabled: true,
        triggerType: 'weekly', days: 0b0011111, time: '08:00', date: '', sunEvent: 'sunset', offset: 0,
        threshold: _schedDefaultCondition(), margin: 1, hold: 5, conditions: [],
        actions: [_schedDefaultAction()],
    };
}

// A schedule without a "trigger" is weekly (see docs/usage-and-api.md).
function _schedTriggerType(s) {
    return (s.trigger && s.trigger.type) || 'weekly';
}

// The days and time of a weekly schedule: at the top level, or in "trigger" when the
// schedule has conditions.
function _schedWeekly(s) {
    const source = (s.trigger && s.trigger.time_local) ? s.trigger : s;
    return { days: source.days_of_week || 0, time: source.time_local || '' };
}

// "YYYY-MM-DD..." -> our weekday bit (Mon=0..Sun=6). Parsed as plain numbers: the
// server sends its own local date, which must not be shifted to the browser's zone.
function _schedWeekdayBit(isoDate) {
    const [y, m, d] = String(isoDate).slice(0, 10).split('-').map(Number);
    return (new Date(y, m - 1, d).getDay() + 6) % 7;
}

function _schedIsButton(type) {
    return type === 'button_on' || type === 'button_off' || type === 'button_toggle';
}
function _schedIsValue(type) {
    return type === 'pool_setpoint' || type === 'spa_setpoint' || type === 'chlorinator_percent' || type === 'spa_chlorinator_percent';
}
function _schedIsHeater(type) {
    return type === 'heater_on' || type === 'heater_off';
}

// "HH:MM" -> minutes from local midnight (0..1439). Tolerant of bad input.
function _schedHm(t) {
    const parts = String(t || '00:00').split(':');
    const h = Number(parts[0]) || 0;
    const m = Number(parts[1]) || 0;
    return ((h * 60) + m) % 1440;
}
function _schedFmtMin(min) {
    const m = ((min % 1440) + 1440) % 1440;
    // Locale-digit clock time (zero-padded to 2 integer digits); the ':' is the
    // standard time separator across the locales we ship.
    const n = window.AquaI18n.formatNumber;
    return `${n(Math.floor(m / 60), { minimumIntegerDigits: 2 })}:${n(m % 60, { minimumIntegerDigits: 2 })}`;
}

// The days on which a span that starts with `on` ends: the following days for an overnight span.
// Mirrors Scheduling::SpanOffDays on the server.
function _schedSpanOffDays(on, off) {
    const days = (on.days_of_week || 0) & 0x7f;
    if (_schedHm(off.time_local) >= _schedHm(on.time_local)) { return days; }
    return ((days << 1) | (days >> 6)) & 0x7f;
}

function _schedToForm(s) {
    const f = _schedDefaultForm();
    f.name = s.name || '';
    f.enabled = s.enabled !== false;
    const trigger = s.trigger || {};
    f.triggerType = _schedTriggerType(s);
    if (f.triggerType === 'weekly') {
        const weekly = _schedWeekly(s);
        f.days = weekly.days;
        f.time = weekly.time || '08:00';
    } else if (f.triggerType === 'once') {
        f.date = trigger.date || '';
        f.time = trigger.time_local || '08:00';
    } else if (f.triggerType === 'sun') {
        f.days = trigger.days_of_week || 0;
        f.sunEvent = trigger.event || 'sunset';
        f.offset = trigger.offset_minutes || 0;
    } else if (f.triggerType === 'threshold') {
        f.threshold = { reading: trigger.reading, op: trigger.op, value: trigger.value, unit: trigger.unit };
        f.margin = trigger.margin;
        f.hold = trigger.hold_minutes;
    }
    f.conditions = (s.conditions || []).map((c) => ({ ...c }));
    f.actions = _schedActions(s).map((a) => ({ ..._schedDefaultAction(), ...a }));
    return f;
}

function _schedFormToPayload(f) {
    const actions = f.actions.map((a) => {
        const action = { type: a.type };
        if (_schedIsButton(a.type) || _schedIsHeater(a.type) || a.type === 'circulation_mode') { action.target = a.target; }
        if (_schedIsButton(a.type) && a.target_id) { action.target_id = a.target_id; }
        if (_schedIsValue(a.type)) { action.value = Number(a.value); }
        return action;
    });
    const condition = (c) => ({ reading: c.reading, op: c.op, value: Number(c.value), unit: c.unit });
    const payload = { name: f.name, enabled: f.enabled, conditions: f.conditions.map(condition) };
    if (actions.length === 1) { payload.action = actions[0]; } else { payload.actions = actions; }
    if (f.triggerType === 'once') {
        payload.trigger = { type: 'once', date: f.date, time_local: f.time };
    } else if (f.triggerType === 'sun') {
        payload.trigger = { type: 'sun', event: f.sunEvent, offset_minutes: Number(f.offset) || 0, days_of_week: f.days };
    } else if (f.triggerType === 'threshold') {
        payload.trigger = { type: 'threshold', ...condition(f.threshold), margin: Number(f.margin), hold_minutes: Number(f.hold) };
    } else {
        payload.trigger = { type: 'weekly', days_of_week: f.days, time_local: f.time };
    }
    return payload;
}

// The devices that a schedule can switch. The id identifies a device; several auxiliaries can have
// the same label, so their names also show the relay ("Swim Jet (Aux3)").
function _schedDevices(buttons) {
    const relays = new Map();
    for (const b of buttons) {
        if (!b.label || !b.hardware_id) { continue; }
        const key = b.label.toLowerCase();
        relays.set(key, (relays.get(key) || new Set()).add(b.hardware_id));
    }
    const byName = new Map();
    for (const b of buttons) {
        if (!b.id || !b.label) { continue; }
        const shared = (relays.get(b.label.toLowerCase())?.size || 0) > 1;
        const name = (shared && b.hardware_id) ? `${b.label} (${b.hardware_id})` : b.label;
        // A colour light and its relay have one label: list the relay.
        if (!byName.has(name) || b.hardware_id) { byName.set(name, { id: b.id, label: b.label, name, shared }); }
    }
    return [...byName.values()];
}

// Do two weekly programs operate at the same time? A program that ends at or before its start
// continues on the next day, and Sunday night continues on Monday.
function _schedSpanSummary(c) {
    const isOvernight = _schedHm(c.off_local) <= _schedHm(c.on_local);
    return isOvernight ? window.AquaI18n.t('sched.span_next_day', { on: c.on_local, off: c.off_local }) : `${c.on_local}–${c.off_local}`;
}

function _schedOverlap(a, b) {
    const WEEK = 7 * 1440;
    const length = (e) => (((e.end - e.start) + 1440) % 1440) || 1440;
    const starts = (e) => SCHED_DAYS.filter((d) => (e.days & (1 << d.bit)) !== 0).map((d) => (d.bit * 1440) + e.start);
    const after = (from, to) => ((to - from) + WEEK) % WEEK;
    return starts(a).some((x) => starts(b).some((y) => after(x, y) < length(a) || after(y, x) < length(b)));
}

function schedulesView() {
    return {
        appAvailable: true,          // app scheduler enabled (--schedules-file)
        loading: false,
        error: '',
        schedules: [],               // app-side point schedules
        controller: { status: 'pending_capture', active_group: '', auto_switch: null, revision: 0, reading: false, unread_programs: 0, schedules: [], filtration: { pumps: [] } },
        devices: [],                 // {id, label, name}: the name is different for each device
        filterPumps: [],             // labels of the filter pumps
        poolHeaters: [],             // labels of the heaters of the pool, not solar heat
        locationSet: true,           // sunrise/sunset schedules need a location in Settings
        editing: null,               // null | 'new' | <uuid>
        form: _schedDefaultForm(),
        get days() {
            return SCHED_DAYS.map((d) => ({ bit: d.bit, label: window.AquaI18n.t(d.labelKey) }));
        },
        get triggerTypes() {
            return SCHED_TRIGGER_TYPES.map((x) => ({ value: x.value, label: window.AquaI18n.t(x.labelKey) }));
        },
        get sunEvents() {
            return SCHED_SUN_EVENTS.map((x) => ({ value: x.value, label: window.AquaI18n.t(x.labelKey) }));
        },
        get readings() {
            return SCHED_READINGS.map((x) => ({ value: x.value, label: window.AquaI18n.t(x.labelKey) }));
        },
        get hasTime() { return this.form.triggerType === 'weekly' || this.form.triggerType === 'once'; },
        get heaters() {
            return SCHED_HEATERS.map((x) => ({ value: x.value, label: window.AquaI18n.t(x.labelKey) }));
        },
        get canAddAction() { return this.form.actions.length < SCHED_MAX_ACTIONS; },
        addAction() { this.form.actions.push(_schedDefaultAction()); },
        removeAction(index) { this.form.actions.splice(index, 1); },
        moveActionUp(index) { this.form.actions.splice(index - 1, 0, this.form.actions.splice(index, 1)[0]); },
        // A target only makes sense for the kind of action it was chosen for.
        actionTypeChanged(a) { a.target = _schedIsHeater(a.type) ? 'pool' : ''; a.target_id = ''; },
        deviceChanged(a) { a.target = this._device(a.target_id)?.label || a.target; },

        _device(id) { return this.devices.find((d) => d.id === id); },
        _isSharedLabel(label) { return this.devices.some((d) => d.shared && d.label.toLowerCase() === (label || '').toLowerCase()); },
        // What to call the device of a button action.
        deviceName(a) { return this._device(a.target_id)?.name || a.target || ''; },
        // The devices to choose from, plus the one that the action has now if it is not in the list.
        deviceChoices(a) {
            if ((!a.target && !a.target_id) || this._device(a.target_id)) { return this.devices; }
            return [{ id: a.target_id, name: a.target || a.target_id }, ...this.devices];
        },
        // An older schedule has only a label: select its device, if only one device has that label.
        _withDeviceIds(form) {
            for (const a of form.actions) {
                if (!_schedIsButton(a.type) || a.target_id || this._isSharedLabel(a.target)) { continue; }
                a.target_id = this.devices.find((d) => d.label === a.target)?.id || '';
            }
            return form;
        },
        get needsSerialAdapter() {
            return this.form.actions.some((a) => _schedIsHeater(a.type) || a.type === 'circulation_mode');
        },
        get canAddCondition() { return this.form.conditions.length < SCHED_MAX_CONDITIONS; },
        addCondition() { this.form.conditions.push(_schedDefaultCondition()); },
        removeCondition(index) { this.form.conditions.splice(index, 1); },
        // Switching between salt and a temperature changes the unit, so the old value
        // no longer means anything.
        readingChanged(c) {
            const isSalt = c.reading === 'salt';
            if (isSalt === (c.unit === 'ppm')) { return; }
            c.unit = isSalt ? 'ppm' : _schedTempUnit();
            c.value = isSalt ? 3000 : _schedDefaultCondition().value;
            if (c === this.form.threshold) { this.form.margin = isSalt ? 100 : 1; }
        },
        unitLabel(c) { return c.unit === 'ppm' ? 'ppm' : `°${c.unit}`; },
        conditionSummary(c) {
            const i18n = window.AquaI18n;
            return i18n.t(c.op === 'below' ? 'sched.condition_below' : 'sched.condition_above', {
                reading: i18n.t('sched_reading.' + c.reading),
                value: `${i18n.formatNumber(c.value)} ${this.unitLabel(c)}`,
            });
        },
        conditionsSummary(s) {
            const list = (s && s.conditions) || [];
            if (list.length === 0) { return ''; }
            return window.AquaI18n.t('sched.only_if', { conditions: list.map((c) => this.conditionSummary(c)).join(', ') });
        },
        get actionTypes() {
            return SCHED_ACTION_TYPES.map((a) => ({ value: a.value, label: window.AquaI18n.t(a.labelKey) }));
        },
        view: 'list',                // 'list' | 'timeline'
        timelineDay: 0,              // bit 0..6 (Mon..Sun) shown in the timeline
        editingProgram: null,        // null | 'new' | the controller program being edited
        program: _schedDefaultProgram(),
        panelBusy: false,            // a panel request we sent is not finished yet
        readRequested: false,        // this page asked for the programs and has no result yet
        _readWatch: null,            // the promise of the loop that waits for the end of a read
        _loaded: false,

        onShown() {
            if (!this._loaded) {
                this._loaded = true;
                // Default the timeline to today (JS Sun=0..Sat=6 -> our Mon=0..Sun=6).
                this.timelineDay = (new Date().getDay() + 6) % 7;
            }
            this.load();
        },

        get monitorOnly() {
            try { return Alpine.store('system').monitorOnly; } catch (_) { return false; }
        },

        async load() {
            this.loading = true;
            this.error = '';
            try {
                const resp = await fetch('/api/schedules');
                if (resp.status === 503) { this.appAvailable = false; this.schedules = []; }
                else { this.appAvailable = true; if (resp.ok) { this.schedules = await resp.json(); } }

                try {
                    const c = await fetch('/api/controller/schedules');
                    if (c.ok) {
                        const cj = await c.json();
                        this.controller = {
                            status: cj.status || 'pending_capture',
                            active_group: cj.active_group || '',
                            auto_switch: (typeof cj.auto_switch === 'boolean') ? cj.auto_switch : null,
                            revision: cj.revision || 0,
                            reading: cj.reading === true,
                            unread_programs: cj.unread_programs || 0,
                            schedules: Array.isArray(cj.schedules) ? cj.schedules : [],
                            filtration: cj.filtration || { pumps: [] },
                        };
                    }
                } catch (_) { /* controller source is best-effort */ }

                try {
                    const b = await fetch('/api/equipment/buttons');
                    if (b.ok) {
                        const bj = await b.json();
                        const list = Array.isArray(bj) ? bj : (bj.buttons || []);
                        this.devices = _schedDevices(list);
                        const labels = (isWanted) => list.filter((x) => x.label && isWanted(x)).map((x) => x.label.toLowerCase());
                        this.filterPumps = labels((x) => x.pump_type === 'FilterCirculation');
                        this.poolHeaters = labels((x) => x.device_type === 'Heater' && x.body_of_water === 'Pool');
                    }
                } catch (_) { /* dropdown is best-effort */ }

                try {
                    const p = await fetch('/api/preferences');
                    if (p.ok) { this.locationSet = !!(await p.json()).location; }
                } catch (_) { /* the location hint is best-effort */ }
            } catch (e) {
                this.error = window.AquaI18n.t('sched.load_failed');
            } finally {
                this.loading = false;
            }
            // Another browser, or the app at start-up, can also have started a read.
            if (this.controller.reading) { this._watchRead(); }
        },

        isButtonAction(t) { return _schedIsButton(t); },
        isValueAction(t) { return _schedIsValue(t); },
        isHeaterAction(t) { return _schedIsHeater(t); },

        // An app schedule can be promoted to a controller program only when it is
        // one edge (button_on OR button_off) of a pair the backend can fold into
        // an on→off span: a complementary app schedule must exist that toggles the
        // SAME target the opposite way on the day the span ends. (button_toggle and
        // value/mode actions have no span form and are never promotable.)
        promotableApp(s) {
            const a = (s && s.action) || {};
            if (a.type !== 'button_on' && a.type !== 'button_off') { return false; }
            const want = (a.type === 'button_on') ? 'button_off' : 'button_on';
            const device = (x) => x.target_id || x.target || '';
            const target = device(a);
            // The panel shows only names, so it cannot hold a program for one of several equal names.
            if (this._isSharedLabel(a.target)) { return false; }
            const plainWeekly = (x) => _schedTriggerType(x) === 'weekly' && !(x.conditions || []).length && !x.actions;
            if (!target || s.enabled === false || !plainWeekly(s)) { return false; }
            return (this.schedules || []).some((o) => {
                if (o === s || o.uuid === s.uuid) { return false; }
                const oa = o.action || {};
                const on = (want === 'button_off') ? s : o;
                const off = (want === 'button_off') ? o : s;
                return o.enabled !== false
                    && plainWeekly(o)
                    && oa.type === want
                    && device(oa) === target
                    && (off.days_of_week || 0) === _schedSpanOffDays(on, off);
            });
        },

        actionSummary(s) {
            const t = window.AquaI18n.t;
            const summary = (a) => {
                if (_schedIsButton(a.type)) { return `${t('sched.act_' + a.type.replace('button_', ''))} ${this.deviceName(a)}`; }
                if (a.type === 'circulation_mode') { return t('sched.summary_circulation', { target: a.target }); }
                const label = t('sched_action.' + a.type);
                if (_schedIsHeater(a.type)) { return `${label}: ${t('sched_heater.' + a.target)}`; }
                return _schedIsValue(a.type) ? `${label}: ${window.AquaI18n.formatNumber(a.value)}` : label;
            };
            return _schedActions(s).map(summary).join(', ');
        },

        // One line on the latest run, or '' if the schedule has not come due yet.
        // "accepted" is all the app knows at first; "applied", "unconfirmed" or "failed" follows.
        lastRunSummary(s) {
            const r = s && s.last_result;
            if (!r || !r.status) { return ''; }
            const i18n = window.AquaI18n;
            const byReason = { reading_unavailable: 'sched.result_skipped_no_reading', ambiguous_name: 'sched.result_ambiguous_name' };
            let result = i18n.t(byReason[r.reason] || 'sched.result_' + r.status);
            if (r.action) {
                const n = i18n.formatNumber;
                result = i18n.t('sched.result_action', { result, action: n(r.action), total: n(_schedActions(s).length) });
            }
            return i18n.t('sched.last_run', { time: i18n.formatDateTime(new Date(r.at * 1000)), result });
        },
        lastRunFailed(s) {
            const status = s && s.last_result && s.last_result.status;
            // A skipped run is what the conditions are for, not a fault.
            return !!status && !['accepted', 'applied', 'retrying', 'skipped'].includes(status);
        },

        // When an entry comes due, in words: the days, the date, or the sun event.
        whenSummary(e) {
            const t = window.AquaI18n.t;
            const trigger = (e.owner === 'app' && e.raw.trigger) || {};
            if (trigger.type === 'once') {
                const [y, m, d] = trigger.date.split('-').map(Number);
                return t('sched.once_summary', { date: window.AquaI18n.formatDate(new Date(y, m - 1, d)) });
            }
            if (trigger.type === 'sun') {
                const event = t('sched_trigger.' + trigger.event);
                const offset = trigger.offset_minutes || 0;
                const minutes = window.AquaI18n.formatNumber(Math.abs(offset));
                let when = event;
                if (offset < 0) { when = t('sched.sun_before', { minutes, event }); }
                if (offset > 0) { when = t('sched.sun_after', { minutes, event }); }
                return `${this.daySummary(trigger.days_of_week)} · ${when}`;
            }
            if (trigger.type === 'threshold') { return t('sched.when_threshold', { condition: this.conditionSummary(trigger) }); }
            return this.daySummary(e.days);
        },
        needsLocation(e) {
            return e.owner === 'app' && _schedTriggerType(e.raw) === 'sun' && !this.locationSet;
        },

        daySummary(mask) {
            const t = window.AquaI18n.t;
            const choice = SCHED_PROGRAM_DAYS.find((d) => d.mask === (mask & 0x7f));
            if (choice) { return t(choice.labelKey.replace('day.', 'day_each.')); }
            return SCHED_DAYS.filter((d) => (mask & (1 << d.bit)) !== 0).map((d) => window.AquaI18n.t(d.labelKey)).join(' ') || '—';
        },

        // The seven circles that show on which days of the week an entry operates. An entry that does
        // not repeat by the day of the week has none.
        weekDays(e) {
            const trigger = (e.owner === 'app' && e.raw.trigger) || {};
            if (trigger.type === 'once' || trigger.type === 'threshold') { return []; }
            return this.dayMarks((trigger.type === 'sun') ? trigger.days_of_week : e.days);
        },
        dayMarks(mask) {
            return SCHED_DAYS.map((d) => ({ bit: d.bit, letter: window.AquaI18n.weekdayLetter(d.bit), isOn: (mask & (1 << d.bit)) !== 0 }));
        },

        // --- unified model -------------------------------------------------

        // The device/circuit an app action drives, for conflict-matching and
        // timeline grouping. Setpoint/chlorinator/circulation map to friendly
        // synthetic targets so they get their own timeline rows. A scene has no single
        // target: it gets a row under its own name.
        _appTarget(s) {
            return Array.isArray(s.actions) ? '' : this._actionTarget(s.action || {});
        },
        _actionTarget(a) {
            if (_schedIsButton(a.type)) { return this.deviceName(a); }
            if (a.type.includes('chlorinator')) { return 'Chlorinator'; }
            if (a.type === 'pool_setpoint') { return 'Pool heater'; }
            if (a.type === 'spa_setpoint') { return 'Spa heater'; }
            if (_schedIsHeater(a.type)) { return { pool: 'Pool heater', spa: 'Spa heater', solar: 'Solar heater' }[a.target] || ''; }
            if (a.type === 'circulation_mode') { return 'Circulation'; }
            return '';
        },

        _within(t, start, end) {
            if (end > start) { return t >= start && t < end; }
            if (end < start) { return t >= start || t < end; }  // crosses midnight
            return false;                                        // zero-length span
        },

        // Flag app actions that contradict an active controller program on a
        // shared day: an OFF or TOGGLE on the same device inside the program's
        // ON window. Mutates entries in place (sets .conflict + .conflictMsg).
        _annotateConflicts(entries) {
            const spans = entries.filter((e) => e.owner === 'controller' && e.kind === 'span' && e.enabled);
            for (const e of entries) {
                if (e.owner !== 'app' || !e.enabled) { continue; }
                const switching = _schedActions(e.raw).filter((a) => a.type === 'button_off' || a.type === 'button_toggle');
                for (const sp of spans) {
                    const action = switching.find((a) => a.target && sp.target && a.target.toLowerCase() === sp.target.toLowerCase());
                    if (!action) { continue; }
                    // The morning of an overnight program is on the day after its start day.
                    const isMorning = sp.end <= sp.start && e.start < sp.end;
                    const spanDays = isMorning ? (((sp.days << 1) | (sp.days >> 6)) & 0x7f) : sp.days;
                    if ((spanDays & e.days) === 0) { continue; }
                    if (this._within(e.start, sp.start, sp.end)) {
                        e.conflict = true;
                        sp.conflict = true;
                        e.conflictMsg = window.AquaI18n.t('sched.conflict_msg', {
                            target: action.target,
                            how: window.AquaI18n.t(action.type === 'button_off' ? 'sched.conflict_how_off' : 'sched.conflict_how_toggle'),
                            start: _schedFmtMin(sp.start),
                            end: _schedFmtMin(sp.end),
                        });
                    }
                }
            }
        },

        // The panel can stop the filter pump when a heater of the pool stops: at the end of the program
        // of the heater, or when the water has its set temperature. Tell the user if a program of the
        // pump is exposed to that. A filtration run corrects it, so it gets no note. On a panel with
        // two filter pumps, the behaviour is not known.
        _annotateHeaterOverlaps(entries) {
            if (this.filterPumps.length !== 1) { return; }
            const programs = entries.filter((e) => e.owner === 'controller' && e.enabled);
            const heaters = programs.filter((e) => this.poolHeaters.includes(e.target.toLowerCase()));
            for (const e of programs) {
                if (e.target.toLowerCase() !== this.filterPumps[0] || e.raw.filtration_run) { continue; }
                const names = [...new Set(heaters.filter((h) => _schedOverlap(e, h)).map((h) => h.target))];
                if (names.length === 0) { continue; }
                const t = window.AquaI18n.t;
                e.heaterNote = t('sched.heater_overlap', { heaters: names.join(', ') });
                if (this.canBeFiltrationRun(e.target)) { e.heaterNote += ' ' + t('sched.heater_overlap_fix', { option: t('sched.filtration_run') }); }
            }
        },

        // The weekday bits and minute an app schedule occupies in the list and the
        // timeline. The timeline shows the coming week, so a one-off appears only when
        // it runs within the next seven days, and a sun schedule at its next time.
        _appTiming(s) {
            const type = _schedTriggerType(s);
            if (type === 'weekly') {
                const weekly = _schedWeekly(s);
                return { days: weekly.days, start: _schedHm(weekly.time) };
            }
            if (type === 'threshold') { return { days: 0, start: null }; }   // no known time
            const next = s.next_run_local || '';
            if (type === 'once') {
                const [y, m, d] = next.slice(0, 10).split('-').map(Number);
                const today = new Date();
                today.setHours(0, 0, 0, 0);
                const daysAway = next ? Math.round((new Date(y, m - 1, d) - today) / 86400000) : -1;
                const inWeek = daysAway >= 0 && daysAway < 7;
                return { days: inWeek ? (1 << _schedWeekdayBit(next)) : 0, start: _schedHm(s.trigger.time_local) };
            }
            return { days: next ? (s.trigger.days_of_week || 0) : 0, start: next ? _schedHm(next.slice(11)) : null };
        },

        get unifiedEntries() {
            const out = [];
            for (const c of (this.controller.schedules || [])) {
                out.push({
                    key: `c:${c.id}`, owner: 'controller', editable: false, kind: 'span',
                    name: c.name || c.target || window.AquaI18n.t('sched.unnamed_program'), target: c.target || '',
                    group: c.group || '',
                    days: c.days_of_week || 0, enabled: c.enabled !== false,
                    start: _schedHm(c.on_local), end: _schedHm(c.off_local),
                    summary: _schedSpanSummary(c), raw: c, conflict: false,
                });
            }
            for (const s of (this.schedules || [])) {
                const when = this._appTiming(s);
                out.push({
                    key: `a:${s.uuid}`, owner: 'app', editable: true, kind: 'point',
                    name: s.name || window.AquaI18n.t('sched.unnamed'), target: this._appTarget(s),
                    days: when.days, enabled: s.enabled !== false,
                    start: when.start, end: null,
                    summary: this.actionSummary(s), raw: s, conflict: false,
                });
            }
            this._annotateConflicts(out);
            this._annotateHeaterOverlaps(out);
            // Entries with no known time (start === null) go last.
            out.sort((a, b) => ((a.start ?? 1440) - (b.start ?? 1440)) || a.owner.localeCompare(b.owner));
            return out;
        },

        get conflicts() {
            return this.unifiedEntries.filter((e) => e.conflict && e.owner === 'app');
        },

        get controllerPending() { return this.controller.status === 'pending_capture'; },
        get controllerUnsupported() { return this.controller.status === 'unsupported'; },
        // The program group (A/B or a custom label) the listed controller programs
        // belong to. Only the active group is observable on the wire, so this labels
        // what is shown and hints that another group exists on the controller.
        get controllerActiveGroup() { return this.controller.active_group || ''; },
        // Empty until a panel has shown its Program Group page.
        get autoSwitchNote() {
            if (this.controller.auto_switch === null) { return ''; }
            return window.AquaI18n.t(this.controller.auto_switch ? 'sched.auto_switch_on' : 'sched.auto_switch_off');
        },
        // Programs that the panel holds but the app could not show.
        get unreadProgramsNote() {
            const count = this.controller.unread_programs;
            return (count > 0) ? window.AquaI18n.t('sched.unread_programs', { count }) : '';
        },
        // A program of a filter pump can be a filtration run: the app switches the pump on again if the
        // panel stops it too early. The server lists no pumps if it cannot do this.
        canBeFiltrationRun(target) {
            return (this.controller.filtration.pumps || []).some((name) => name.toLowerCase() === (target || '').toLowerCase());
        },
        // What occurred in the filtration run that is in progress. Empty if there is nothing to tell.
        filtrationNote(c) {
            const run = this.controller.filtration;
            if (!c || !c.id || run.program_id !== c.id) { return ''; }
            const t = window.AquaI18n.t;
            switch (run.status) {
                case 'restarting': return t('sched.filtration_restarting');
                case 'switched_off': return t('sched.filtration_switched_off');
                case 'gave_up': return t('sched.filtration_gave_up');
                default: return run.restarts > 0 ? t('sched.filtration_restarts', { count: run.restarts }) : '';
            }
        },
        get hasControllerSchedules() { return (this.controller.schedules || []).length > 0; },

        // --- timeline ------------------------------------------------------

        get timelineRows() {
            const groups = new Map();
            for (const e of this.unifiedEntries) {
                const isOnDay = (e.days & (1 << this.timelineDay)) !== 0;
                const parts = (e.kind === 'span') ? this._spanParts(e) : [];
                if (!isOnDay && parts.length === 0) { continue; }
                const key = e.target || e.name;
                if (!groups.has(key)) { groups.set(key, { label: key, spans: [], points: [], entries: [] }); }
                const g = groups.get(key);
                g.entries.push(e);
                if (e.kind === 'span') { g.spans.push(...parts); } else { g.points.push(e); }
            }
            return [...groups.values()];
        },

        // The different day selections of the entries in one row.
        rowDays(row) {
            const byText = new Map(row.entries.filter((e) => this.weekDays(e).length > 0).map((e) => [this.whenSummary(e), this.weekDays(e)]));
            return [...byText].map(([text, marks]) => ({ text, marks }));
        },
        // The times above the bar on a phone, where they do not fit in the bar.
        rowTimes(row) {
            const times = row.entries.map((e) => (e.kind === 'span') ? `${_schedFmtMin(e.start)}–${_schedFmtMin(e.end)}` : _schedFmtMin(e.start));
            return [...new Set(times)].join(', ');
        },

        // The text in a bar. Each part of an overnight program shows only its own end, and an arrow to
        // the other day.
        partLabel(part) {
            const start = _schedFmtMin(part.entry.start), end = _schedFmtMin(part.entry.end);
            if (part.continues) { return `${start} →`; }
            return part.isContinued ? `→ ${end}` : `${start}–${end}`;
        },

        // The parts of a program on the selected day. An overnight program has its evening on the day
        // that it starts, and its morning on the day after.
        _spanParts(e) {
            const isOvernight = e.end <= e.start;
            const previous = (this.timelineDay + 6) % 7;
            const parts = [];
            if (isOvernight && e.end > 0 && (e.days & (1 << previous)) !== 0) {
                parts.push({ key: `${e.key}:morning`, entry: e, from: 0, to: e.end, isContinued: true, continues: false });
            }
            if ((e.days & (1 << this.timelineDay)) !== 0) {
                parts.push({ key: e.key, entry: e, from: e.start, to: isOvernight ? 1440 : e.end, isContinued: false, continues: isOvernight && e.end > 0 });
            }
            return parts;
        },

        // The "now" marker is only meaningful when the timeline shows today.
        get showNow() { return this.timelineDay === ((new Date().getDay() + 6) % 7); },
        get nowLeft() {
            const now = new Date();
            const min = (now.getHours() * 60) + now.getMinutes();
            return `${(min / 1440 * 100).toFixed(2)}%`;
        },

        fmtMin(min) { return _schedFmtMin(min); },
        barLeft(part) { return `${(part.from / 1440 * 100).toFixed(2)}%`; },
        barWidth(part) { return `${((part.to - part.from) / 1440 * 100).toFixed(2)}%`; },
        pointLeft(e) { return `${(e.start / 1440 * 100).toFixed(2)}%`; },
        setView(v) { this.view = v; },
        setTimelineDay(bit) { this.timelineDay = bit; },

        // --- CRUD (app schedules) -------------------------------------

        newSchedule() { this.editingProgram = null; this.form = _schedDefaultForm(); this.editing = 'new'; this.error = ''; this.view = 'list'; },
        editSchedule(s) { this.editingProgram = null; this.form = this._withDeviceIds(_schedToForm(s)); this.editing = s.uuid; this.error = ''; this.view = 'list'; },
        cancel() { this.editing = null; this.editingProgram = null; },

        toggleDay(bit) { this.form.days = this.form.days ^ (1 << bit); },
        hasDay(bit) { return (this.form.days & (1 << bit)) !== 0; },

        async save() {
            const payload = _schedFormToPayload(this.form);
            const isNew = this.editing === 'new';
            const url = isNew ? '/api/schedules' : `/api/schedules/${this.editing}`;
            const resp = await fetch(url, {
                method: isNew ? 'POST' : 'PUT',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(payload),
            });
            if (!resp.ok) {
                let detail = '';
                try { detail = await resp.text(); } catch (_) { /* ignore */ }
                this.error = window.AquaI18n.t('sched.save_failed', { status: resp.status, detail });
                return;
            }
            this.editing = null;
            await this.load();
        },

        async toggleEnabled(s) {
            // Send the schedule back as received, so that nothing the form does not know
            // about is lost.
            const { last_result, next_run_local, ...payload } = s;
            payload.enabled = !s.enabled;
            const resp = await fetch(`/api/schedules/${s.uuid}`, {
                method: 'PUT',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(payload),
            });
            await this.load();
            // The usual cause is a one-off whose date has passed: open it for a new date.
            if (!resp.ok && _schedTriggerType(s) === 'once') {
                this.editSchedule(s);
                this.form.enabled = true;
                this.error = window.AquaI18n.t('sched.once_in_past');
            }
        },

        async remove(s) {
            if (!window.confirm(window.AquaI18n.t('sched.delete_confirm', { name: s.name || s.uuid }))) { return; }
            await fetch(`/api/schedules/${s.uuid}`, { method: 'DELETE' });
            await this.load();
        },

        // --- controller programs (asynchronous panel requests) --------------

        // Tell the user why the server refused a panel request.
        _panelError(status) {
            const t = window.AquaI18n.t;
            if (status === 409) { return t('sched.panel_busy'); }
            if (status === 503) { return t('sched.panel_unavailable'); }
            return t('sched.panel_failed');
        },

        // Did the server refuse because several auxiliaries have the name?
        async _isNameRefused(resp) {
            try { return (await resp.json()).reason === 'ambiguous_name'; } catch (_) { return false; }
        },

        // The server accepts a panel request long before the panel has carried it out. Reload until
        // `isDone` says the result is visible. Returns false when it does not show up in time.
        async _awaitPanel(isDone) {
            this.panelBusy = true;
            try {
                for (let i = 0; i < SCHED_PANEL_POLLS; i += 1) {
                    await new Promise((resolve) => { setTimeout(resolve, SCHED_PANEL_POLL_MS); });
                    await this.load();
                    if (isDone()) { return true; }
                }
                return false;
            } finally {
                this.panelBusy = false;
            }
        },

        // The panel accepts each day, weekdays, weekends, or exactly one day.
        get programDayGroups() {
            const t = window.AquaI18n.t;
            const groups = SCHED_PROGRAM_DAYS.slice(0, 3).map((d) => ({ mask: d.mask, label: t(d.labelKey), isOn: this.program.days === d.mask }));
            return [...groups, { mask: 0, label: t('sched.one_day'), isOn: this.isOneDayProgram }];
        },
        get isOneDayProgram() { return SCHED_DAYS.some((d) => this.program.days === (1 << d.bit)); },
        setProgramDays(mask) {
            if (mask !== 0) { this.program.days = mask; }
            else if (!this.isOneDayProgram) { this.program.days = 1 << this.timelineDay; }
        },
        // The panel's own name for a device is not always in the button list, so keep the current one.
        get programTargets() {
            const target = this.program.target;
            const names = this._programNames();
            return (!target || names.includes(target)) ? names : [target, ...names];
        },
        // The panel shows only names, so a name that several auxiliaries have cannot be used.
        _programNames() { return this.devices.filter((d) => !d.shared).map((d) => d.label); },
        get formOpen() { return this.editing !== null || this.editingProgram !== null; },
        get readingPrograms() { return this.readRequested || this.controller.reading; },
        get canWritePrograms() { return !this.monitorOnly && !this.panelBusy && !this.readingPrograms; },

        newProgram() {
            this.program = _schedDefaultProgram();
            this.program.target = this._programNames()[0] || '';
            this.editingProgram = 'new';
            this.error = '';
            this.view = 'list';
        },
        editProgram(c) {
            this.program = { target: c.target, on: c.on_local, off: c.off_local, days: c.days_of_week, filtrationRun: c.filtration_run === true };
            this.editingProgram = c;
            this.error = '';
            this.view = 'list';
        },

        // Send one program request, then wait for the controller's own list to show the result.
        async _sendProgram(url, method, payload, isDone, errors = {}) {
            const t = window.AquaI18n.t;
            this.error = '';
            let resp = null;
            try {
                resp = await fetch(url, {
                    method,
                    headers: { 'Content-Type': 'application/json' },
                    body: payload ? JSON.stringify(payload) : undefined,
                });
            } catch (_) { /* reported below */ }
            if (!resp || !resp.ok) {
                const status = resp ? resp.status : 0;
                const isShared = status === 422 && await this._isNameRefused(resp);
                this.error = isShared ? t('sched.name_shared') : (errors[status] || this._panelError(status));
                return false;
            }

            this.editingProgram = null;
            Alpine.store('toast').show(t('sched.program_sent'), 'info');
            this._awaitPanel(isDone).then((done) => {
                if (done) { Alpine.store('toast').show(t('sched.program_done'), 'info'); }
                else { this.error = t('sched.program_unconfirmed'); }
            });
            return true;
        },

        async saveProgram() {
            const p = this.program;
            if (!p.target || !p.on || !p.off || p.on === p.off) {
                this.error = window.AquaI18n.t('sched.program_incomplete');
                return;
            }
            const payload = { target: p.target, on_local: p.on, off_local: p.off, days_of_week: Number(p.days) };
            const canMark = this.canBeFiltrationRun(p.target);
            if (canMark) { payload.filtration_run = p.filtrationRun; }
            const count = () => this.controller.schedules.filter((c) => _schedSameProgram(c, payload)).length;
            const before = count();
            const existing = this.editingProgram;
            if (existing === 'new') {
                await this._sendProgram('/api/controller/schedules', 'POST', payload, () => count() > before);
                return;
            }
            if (_schedSameProgram(existing, payload)) {
                if (!canMark || payload.filtration_run === (existing.filtration_run === true)) { this.editingProgram = null; return; }   // nothing changed
                await this._saveFiltrationRun(existing, payload);
                return;
            }
            await this._sendProgram(`/api/controller/schedules/${encodeURIComponent(existing.id)}`, 'PUT', payload, () => count() > before);
        },

        // The app itself stores this choice, so there is no wait for the panel.
        async _saveFiltrationRun(existing, payload) {
            this.error = '';
            let resp = null;
            try {
                resp = await fetch(`/api/controller/schedules/${encodeURIComponent(existing.id)}`, {
                    method: 'PUT',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(payload),
                });
            } catch (_) { /* reported below */ }
            if (!resp || !resp.ok) { this.error = window.AquaI18n.t('sched.save_failed', { status: resp ? resp.status : 0, detail: '' }); return; }
            this.editingProgram = null;
            await this.load();
        },

        async removeProgram(c) {
            const ask = window.AquaI18n.t('sched.program_delete_confirm', { target: c.target, on: c.on_local, off: c.off_local });
            if (!window.confirm(ask)) { return; }
            const count = () => this.controller.schedules.filter((x) => _schedSameProgram(x, c)).length;
            const before = count();
            await this._sendProgram(`/api/controller/schedules/${encodeURIComponent(c.id)}`, 'DELETE', null, () => count() < before);
        },

        // Move a controller program into the app as an ON and an OFF schedule. The server deletes the
        // controller's copy only after the app's copy is saved.
        async adopt(c) {
            if (!window.confirm(window.AquaI18n.t('sched.adopt_confirm', { target: c.target }))) { return; }
            const count = () => this.controller.schedules.filter((x) => _schedSameProgram(x, c)).length;
            const before = count();
            const errors = { 422: window.AquaI18n.t('sched.adopt_no_span') };
            await this._sendProgram(`/api/controller/schedules/${encodeURIComponent(c.id)}/adopt`, 'POST', null, () => count() < before, errors);
        },

        async refreshController() {
            if (!this.canWritePrograms) { return; }
            this.readRequested = true;   // before the request, so that a second press does nothing
            this.error = '';
            const before = this.controller.revision;
            try {
                let status = 0;
                try { status = (await fetch('/api/controller/schedules/refresh', { method: 'POST' })).status; } catch (_) { /* reported below */ }
                if (status !== 200) { this.error = this._panelError(status); return; }

                await this._watchRead();
                if (this.controller.revision === before) { this.error = window.AquaI18n.t('sched.read_failed'); }
                else { Alpine.store('toast').show(window.AquaI18n.t('sched.read_done'), 'info'); }
            } finally {
                this.readRequested = false;
            }
        },

        // Reload until the server says that the panel has finished the read. All callers share one
        // loop. It reloads at least one time, because a load from before the read has old data.
        _watchRead() {
            if (!this._readWatch) {
                this._readWatch = (async () => {
                    do {
                        await new Promise((resolve) => { setTimeout(resolve, SCHED_PANEL_POLL_MS); });
                        await this.load();
                    } while (this.controller.reading);
                })().finally(() => { this._readWatch = null; });
            }
            return this._readWatch;
        },

        // --- promote an app edge-pair to a controller program -------------

        // Localize a backend blocker code from the 400 { blockers:[...] } list.
        _promoteBlockerText(code) {
            const t = window.AquaI18n.t;
            switch (code) {
                case 'day_selection_not_expressible': return t('sched.promote_blocker_day_selection_not_expressible');
                case 'target_missing': return t('sched.promote_blocker_target_missing');
                case 'time_invalid': return t('sched.promote_blocker_time_invalid');
                case 'action_not_on_off': return t('sched.promote_blocker_action_not_on_off');
                default: return code;
            }
        },

        async promote(s) {
            this.error = '';
            let resp;
            try {
                resp = await fetch(`/api/schedules/${s.uuid}/promote`, { method: 'POST' });
            } catch (_) {
                this.error = window.AquaI18n.t('sched.promote_failed');
                return;
            }
            if (resp.ok) {
                Alpine.store('toast').show(window.AquaI18n.t('sched.promote_queued'), 'info');
                // The server removes the app schedules once the controller lists the program.
                this._awaitPanel(() => !this.schedules.some((o) => o.uuid === s.uuid)).then((done) => {
                    if (done) { Alpine.store('toast').show(window.AquaI18n.t('sched.program_done'), 'info'); }
                    else { this.error = window.AquaI18n.t('sched.program_unconfirmed'); }
                });
                return;
            }
            if (resp.status === 400) {
                let blockers = [];
                try { const data = await resp.json(); blockers = Array.isArray(data.blockers) ? data.blockers : []; } catch (_) { /* ignore */ }
                const reasons = blockers.map((b) => this._promoteBlockerText(b)).filter(Boolean).join(' ');
                this.error = window.AquaI18n.t('sched.promote_not_representable', { reasons: reasons || window.AquaI18n.t('sched.promote_reason_unknown') });
                return;
            }
            if (resp.status === 422) {
                this.error = window.AquaI18n.t(await this._isNameRefused(resp) ? 'sched.name_shared' : 'sched.promote_no_span');
                return;
            }
            if (resp.status === 409) {
                let reason = '';
                try { reason = (await resp.json()).reason || ''; } catch (_) { /* ignore */ }
                if (reason === 'already_on_controller') { this.error = window.AquaI18n.t('sched.promote_on_controller'); }
                else if (reason === 'promotion_pending') { this.error = window.AquaI18n.t('sched.promote_pending'); }
                else { this.error = this._panelError(resp.status); }
                return;
            }
            this.error = window.AquaI18n.t('sched.promote_failed');
        },
    };
}
