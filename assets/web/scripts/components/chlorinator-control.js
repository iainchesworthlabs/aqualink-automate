/**
 * Chlorinator (SWG) tile — shows the ACTUAL reported output and lets the user
 * set the TARGET output inline. The chlorinator is configured by output %, not an
 * on/off relay, so the control is a 0–100 target slider plus a boost toggle.
 *
 * Commands go via POST /api/equipment/chlorinator (ICommandDispatcher::
 * SetChlorinatorPercentage / SetChlorinatorBoost, which the backend turns into
 * iAQ panel navigation). The target slider seeds from the live CONFIGURED setpoint
 * (chlorinator.setpoint_percent) until the user grabs it, then submits on "Set".
 * "SWG Output" still shows the instantaneous generating %, which is 0 while idle —
 * so it is captioned with the server-derived chlorinator.generating_reason, which
 * distinguishes a chlorinator that is switched OFF from one that is configured and
 * healthy but not producing because the filter pump is not running.
 */
function chlorinatorControl() {
    // The server answers as soon as a command is QUEUED; the panel then walks its menus before the
    // new value is on the wire (measured ~11 s for a 5% step and ~17 s for a 15% change). The
    // submit controls are held for about one walk. The confirmation can take longer than that, so
    // after the hold a new command is allowed while the old one is still being followed.
    const SUBMIT_HOLD_MS = 25000;
    // The POST itself only queues the command, so it answers in well under a second; a request that
    // has not answered after this long is dead, and must not leave `busy` (and the controls) held.
    const POST_TIMEOUT_MS = 15000;

    // Instantaneous reported output (the "SWG Output" gauge); 0 while the cell is idle.
    function actualNum() {
        const v = Alpine.store('pool').swgGeneratingPercent;
        const n = (v === '--' || v == null) ? NaN : Number(v);
        return isNaN(n) ? null : Math.max(0, Math.min(100, Math.round(n)));
    }

    // Configured output setpoint for ONE body. Pool and spa are INDEPENDENT on the panel —
    // you can run the spa at 70% and the pool at 40% — so each has its own slider and each
    // seeds from its own value, never from a single "active body" figure.
    function setpointNum(body) {
        const v = Alpine.store('pool')[body === 'spa' ? 'swgSpaSetpoint' : 'swgPoolSetpoint'];
        const n = (v === '--' || v == null) ? NaN : Number(v);
        return isNaN(n) ? null : Math.max(0, Math.min(100, Math.round(n)));
    }

    return {
        // One target per body, each tracking its own configured setpoint until grabbed.
        targets: { pool: 50, spa: 50 },
        touched: { pool: false, spa: false },
        boost: false,
        busy: false,
        feedback: '',    // '' | 'applied' | 'rejected' | 'unconfirmed'
        // Why the last command was refused, shown inline beside the control. A toast alone is
        // easy to miss (it can sit behind other fixed UI), and "still being applied" is
        // exactly the message a user needs to see at the moment they click Set again.
        reason: '',
        // target ('pool' | 'spa' | 'boost') -> id of its accepted command while the result is not known.
        pending: { pool: null, spa: null, boost: null },
        holding: false,
        _timer: null,
        _holdTimer: null,
        _reasonTimer: null,

        get isPending() { return Object.values(this.pending).some(id => id !== null); },

        // The SUBMIT controls (Set, Boost) are held while a request is in flight OR the panel is
        // still applying one: the panel takes one goal at a time, so a second click mid-walk is a
        // guaranteed 409. The target SLIDERS are deliberately not held by a pending set -- dragging
        // one sends nothing, and freezing both rows for the whole menu walk read as
        // "I can't change the target any more". They are held only while a request is in flight.
        get locked() { return this.busy || (this.isPending && this.holding); },

        get present() {
            return Alpine.store('pool').chlorinatorPresent === true;
        },

        // The targets shown are what the server remembered from the last run and the panel has
        // not yet confirmed them (it may have been changed since, at the panel or in iAqualink).
        get setpointsCached() {
            return Alpine.store('pool').swgSetpointsCached === true;
        },

        // Actual (reported) output.
        get actual() { const n = actualNum(); return n == null ? 0 : n; },
        get actualLabel() { const n = actualNum(); return n == null ? '--' : (window.AquaI18n.formatNumber(n) + '%'); },

        // One-line explanation of that output, from the server-derived reason. A bare "0%"
        // reads as "the chlorinator is off or broken" even when it is configured, healthy and
        // simply waiting for the filter pump — this is the line that says which it is. Empty
        // while generating, so the number stands alone when it needs no explanation.
        get reasonLabel() { return Alpine.store('pool').chlorinatorReasonLabel; },

        // Everything except a real cell fault is informational -- style it muted so a waiting
        // (or not-yet-scraped) chlorinator does not read as a broken one.
        get reasonIsIdle() {
            const r = String(Alpine.store('pool').swgGeneratingReason || '');
            return r === 'PumpOff' || r === 'Idle' || r === 'Off' || r === 'Unknown';
        },

        // Only offer the spa row on a system that actually has a spa body.
        get bodies() { return Alpine.store('pool').hasDualBody ? ['pool', 'spa'] : ['pool']; },

        bodyLabel(body) { return window.AquaI18n.t(body === 'spa' ? 'common.spa' : 'common.pool'); },

        target(body) { return this.targets[body]; },
        setTarget(body, value) { this.targets[body] = Number(value); this.touched[body] = true; },

        // "Set" is meaningful when this body's target differs from its configured setpoint
        // (or, until that is known, the live actual output).
        changed(body) {
            const ref = setpointNum(body);
            const base = (ref == null) ? this.actual : ref;
            return Number(this.targets[body]) !== base;
        },

        // Health -> colour + band + label.
        get healthColor() {
            const h = String(Alpine.store('pool').chlorinatorHealth || '');
            if (h === 'Ok' || h === 'TurningOff') return 'var(--gauge-good)';
            if (h.startsWith('Warning')) return 'var(--gauge-warn)';
            if (h.startsWith('Error') || h === 'GeneralFault') return 'var(--gauge-bad)';
            return 'var(--text-muted)';
        },
        get healthBand() {
            const h = String(Alpine.store('pool').chlorinatorHealth || '');
            if (h === 'Ok' || h === 'TurningOff') return 'good';
            if (h.startsWith('Warning')) return 'okay';
            if (h.startsWith('Error') || h === 'GeneralFault') return 'bad';
            return null;
        },
        get healthLabel() {
            return Alpine.store('pool').chlorinatorHealthLabel;
        },

        // Every OTHER active health flag, translated, for a secondary "also:" list under
        // the primary badge above. Empty unless the cell is reporting more than one flag
        // at once (the wire status byte is a true bitfield).
        get secondaryHealthLabels() {
            const pool = Alpine.store('pool');
            const all = pool.chlorinatorHealthFlags;
            if (!Array.isArray(all) || all.length <= 1) { return []; }
            const primary = pool.chlorinatorHealth;
            return pool.chlorinatorHealthFlagsLabels.filter((_, i) => all[i] !== primary);
        },

        init() {
            // Track the live CONFIGURED setpoint into the target slider until the user grabs
            // it. The setpoint usually arrives on a poll AFTER this mounts, and can update
            // later (e.g. a fresh menu scrape), so keep re-seeding rather than latching once.
            this._seed();
            this._timer = setInterval(() => {
                if (this.touched.pool && this.touched.spa) { clearInterval(this._timer); this._timer = null; return; }
                this._seed();
            }, 1000);
        },

        destroy() {
            if (this._timer) { clearInterval(this._timer); this._timer = null; }
            if (this._holdTimer) { clearTimeout(this._holdTimer); this._holdTimer = null; }
            if (this._reasonTimer) { clearTimeout(this._reasonTimer); this._reasonTimer = null; }
        },

        _seed() {
            for (const body of ['pool', 'spa']) {
                if (this.touched[body]) { continue; }
                const n = setpointNum(body);
                if (n != null) { this.targets[body] = n; }
            }
            return true;
        },

        async setPercent(body) {
            const requested = Number(this.targets[body]);
            const accepted = await this._post({ percentage: requested, body: body });
            if (accepted) { await this._follow(body, accepted.percentage?.command_id); }
        },

        // Show "Applying" until the server reports what became of the accepted command.
        // Resolves with that outcome, or with null when a newer command for the target took over.
        async _follow(target, commandId) {
            this.pending[target] = commandId ?? '';
            this.feedback = '';
            this.reason = '';
            this.holding = true;
            if (this._holdTimer) { clearTimeout(this._holdTimer); }
            this._holdTimer = setTimeout(() => { this.holding = false; this._holdTimer = null; }, SUBMIT_HOLD_MS);

            const outcome = await Alpine.store('pool').awaitCommandOutcome(commandId);
            if (this.pending[target] !== (commandId ?? '')) { return null; }
            this.pending[target] = null;

            if (outcome === 'Applied') {
                this._showFeedback('applied', 2500);
            } else if (outcome === 'Failed') {
                this._showFeedback('rejected', 6000);
                this._showReason(window.AquaI18n.t('toast.command_not_sent'));
            } else {
                this._showFeedback('unconfirmed', 6000);
            }

            if (outcome !== 'Applied') {
                // Re-read the server's view rather than leave the screen on whatever the last push said.
                Alpine.store('pool')._fetchEquipment();
            }
            return outcome;
        },

        _showFeedback(feedback, durationMs) {
            this.feedback = feedback;
            setTimeout(() => { if (this.feedback === feedback) { this.feedback = ''; } }, durationMs);
        },

        _showReason(reason) {
            this.reason = reason;
            if (this._reasonTimer) { clearTimeout(this._reasonTimer); }
            this._reasonTimer = setTimeout(() => { this.reason = ''; this._reasonTimer = null; }, 8000);
        },

        async toggleBoost() {
            const next = !this.boost;
            const accepted = await this._post({ boost: next });
            if (!accepted) { return; }

            this.boost = next;
            if (await this._follow('boost', accepted.boost?.command_id) === 'Failed') { this.boost = !next; }
        },

        // Resolves with the response body of an accepted command, or with null.
        async _post(payload) {
            // Belt-and-suspenders alongside the button's :disabled="busy" binding: a second
            // click landing before Alpine re-renders that attribute (or any other reentrant
            // call) is a no-op rather than firing a duplicate request the panel is still
            // mid-way through the first one -- the exact overlap that used to surface as a
            // misleading "rejected" once the server had no way to say "busy, try again".
            if (this.busy) { return null; }
            this.busy = true;
            this.feedback = '';
            const abort = new AbortController();
            const abortTimer = setTimeout(() => abort.abort(), POST_TIMEOUT_MS);
            try {
                const resp = await fetch('/api/equipment/chlorinator', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(payload),
                    signal: abort.signal,
                });
                if (!resp.ok) {
                    this._showFeedback('rejected', 2500);
                    // A rejected command is an expected operational outcome (e.g. a previous
                    // chlorinator command is still being applied — HTTP 409), not a UI fault —
                    // warn, don't error, and tell the user why so a same-value retry a moment
                    // later doesn't read as a mysterious failure.
                    const reason = await this._readErrorReason(resp);
                    console.warn(`Chlorinator command rejected (HTTP ${resp.status}):`, reason);
                    Alpine.store('toast').show(window.AquaI18n.t('toast.chlorinator_failed_reason', { reason }), 'error');
                    this._showReason(reason);
                    return null;
                }
                return await resp.json();
            } catch (e) {
                this._showFeedback('rejected', 2500);
                Alpine.store('toast').show(window.AquaI18n.t('toast.chlorinator_failed_conn'), 'error');
                this._showReason(window.AquaI18n.t('toast.chlorinator_failed_conn'));
                return null;
            } finally {
                clearTimeout(abortTimer);
                this.busy = false;
            }
        },

        // Mirrors pool-store's _readErrorReason: the server's structured {error, code} body
        // translated via the catalog when a matching 'error.<code>' key exists, else its raw
        // English message, else the HTTP status text.
        async _readErrorReason(resp) {
            try {
                const text = await resp.text();
                if (text) {
                    try {
                        const j = JSON.parse(text);
                        const translated = window.AquaI18n.apiError(j, null);
                        if (translated) { return String(translated); }
                    } catch (_) { /* not JSON — use raw text */ }
                    return text;
                }
            } catch (_) { /* body unreadable */ }
            return resp.statusText || `HTTP ${resp.status}`;
        },
    };
}
