/**
 * Setup overlay — guided setup of the controller connection and main services.
 *
 *   GET  /api/setup               -> { needed, connected, change_blocked, locked,
 *                                      restart_required, settings, ... }
 *   GET  /api/setup/serial-ports  -> { ports: [{ name, description }] }
 *   POST /api/setup/test          { type, serial_port | remote_serial_port, transport }
 *   PUT  /api/setup               (the groups that the server does not lock)
 *
 * It opens by itself when the application has no connection to a controller and
 * this client may correct that; otherwise by `setup:open` on window, from the
 * banner or the Settings page. The server uses saved settings after a restart.
 */
function setupView() {
    const DISMISSED_KEY = 'aqualink_setup_dismissed';
    const RECHECK_MS = 10000;
    let recheckTimer = 0;

    return {
        open: false,
        step: 'connection',
        steps: ['connection', 'control', 'services', 'finish'],

        status: null,
        ports: [],
        form: null,            // The `settings` of the server, plus the fields below.
        otherPort: false,      // The user types the name of the port.
        password: '',

        testing: false,
        testResult: null,
        testError: '',

        saving: false,
        saved: false,
        error: '',

        init() {
            window.addEventListener('auth:ready', () => this.checkOnStart());
            if (this.$store.auth.ready) { this.checkOnStart(); }
        },

        // --- Status ---------------------------------------------------------

        get bannerVisible() {
            return !!this.status && this.status.needed && !this.status.change_blocked && !this.open;
        },

        get canChange() {
            return !!this.status && !this.status.change_blocked;
        },

        locked(group) {
            return !!this.status && this.status.locked.includes(group);
        },

        async checkOnStart() {
            if (!this.$store.auth.can('system.admin')) { return; }
            if (!await this._load()) { return; }

            let dismissed = false;
            try { dismissed = !!sessionStorage.getItem(DISMISSED_KEY); } catch (_) { /* storage unavailable */ }
            if (this.status.needed && !this.status.connected && this.canChange && !this.status.restart_required && !dismissed) {
                this.show();
            }
        },

        async _load() {
            try {
                const resp = await fetch('/api/setup');
                if (!resp.ok) { this.error = await this._errorText(resp); return false; }
                this.status = await resp.json();
                // The banner goes away by itself when the controller is heard.
                clearTimeout(recheckTimer);
                if (this.status.needed) { recheckTimer = setTimeout(() => this._load(), RECHECK_MS); }
                return true;
            } catch (_) {
                this.error = window.AquaI18n.t('admin.error_network');
                return false;
            }
        },

        // --- Overlay --------------------------------------------------------

        async show() {
            if (!this.$store.auth.can('system.admin')) { return; }
            this.open = true;
            this.step = 'connection';
            this.saved = false;
            this.password = '';
            this._clearTest();

            this.error = '';
            this.form = null;
            if (!await this._load()) { return; }

            const { connection, emulation, mqtt, matter, history, schedules } = this.status.settings;
            this.form = {
                connection: { serial_port: '', remote_serial_port: '', transport: 'rfc2217', ...connection },
                // A new connection can be another controller, so sending is off until the user says yes.
                emulation: { enabled: emulation.enabled && !this.status.needed },
                mqtt: { ...mqtt },
                matter: { ...matter },
                history: { ...history },
                schedules: { ...schedules },
            };
            await this.loadPorts();
        },

        hide() {
            this.open = false;
            try { sessionStorage.setItem(DISMISSED_KEY, '1'); } catch (_) { /* storage unavailable */ }
        },

        get stepNumber() { return this.steps.indexOf(this.step) + 1; },

        go(offset) {
            const next = this.steps[this.stepNumber - 1 + offset];
            if (next) { this.step = next; }
        },

        // --- Connection -----------------------------------------------------

        async loadPorts() {
            try {
                const resp = await fetch('/api/setup/serial-ports');
                this.ports = resp.ok ? (await resp.json()).ports : [];
            } catch (_) {
                this.ports = [];
            }

            const current = this.form.connection.serial_port;
            const listed = this.ports.some((p) => p.name === current);
            if (!listed && this.ports.length > 0 && !this.status.connected) {
                this.form.connection.serial_port = this.ports[0].name;
                this.otherPort = false;
            } else {
                this.otherPort = !listed;
            }
        },

        choosePort(value) {
            this._clearTest();
            this.otherPort = (value === '');
            if (value) { this.form.connection.serial_port = value; }
        },

        portLabel(port) {
            return port.description ? `${port.name} (${port.description})` : port.name;
        },

        connectionBody() {
            const c = this.form.connection;
            return c.type === 'network'
                ? { type: 'network', remote_serial_port: c.remote_serial_port.trim(), transport: c.transport }
                : { type: 'local', serial_port: c.serial_port.trim() };
        },

        get connectionValid() {
            if (!this.form) { return false; }
            const c = this.connectionBody();
            return c.type === 'network' ? /^\S+:\d+$/.test(c.remote_serial_port) : c.serial_port.length > 0;
        },

        get canTest() {
            return this.canChange && !this.testing && this.connectionValid;
        },

        _clearTest() {
            this.testResult = null;
            this.testError = '';
        },

        async test() {
            if (!this.canTest) { return; }
            this._clearTest();
            this.testing = true;
            try {
                const resp = await this._send('POST', '/api/setup/test', this.connectionBody());
                if (!resp.ok) { this.testError = await this._errorText(resp); return; }
                this.testResult = await resp.json();
            } catch (_) {
                this.testError = window.AquaI18n.t('admin.error_network');
            } finally {
                this.testing = false;
            }
        },

        testText() {
            if (!this.testResult) { return ''; }
            const { outcome, messages_received: count, detail } = this.testResult;
            return outcome === 'messages'
                ? Alpine.store('i18n').tn('setup.test_messages', count)
                : window.AquaI18n.t('setup.test_' + outcome, { detail });
        },

        // --- Save -----------------------------------------------------------

        get mqttValid() {
            const m = this.form && this.form.mqtt;
            return !!m && (!m.enabled || (m.host.trim().length > 0 && Number.isInteger(m.port) && m.port >= 1 && m.port <= 65535));
        },

        // A Home Assistant that uses the two connections shows each device two times.
        get duplicateRisk() {
            const { mqtt, matter } = this.form || {};
            return !!mqtt && mqtt.enabled && mqtt.home_assistant && matter.enabled;
        },

        get canSave() {
            return this.canChange && !this.saving
                && (this.locked('connection') || this.connectionValid)
                && (this.locked('mqtt') || this.mqttValid);
        },

        // Only the groups that the server does not lock.
        requestBody() {
            const { mqtt, matter, emulation, history, schedules } = this.form;
            const groups = {
                connection: this.connectionBody(),
                emulation,
                mqtt: mqtt.enabled
                    ? { enabled: true, host: mqtt.host.trim(), port: mqtt.port, username: mqtt.username.trim(), tls: mqtt.tls, home_assistant: mqtt.home_assistant }
                    : { enabled: false },
                matter: { enabled: matter.enabled },
                history: { enabled: history.enabled },
                schedules: { enabled: schedules.enabled },
            };
            if (mqtt.enabled && this.password) { groups.mqtt.password = this.password; }
            return Object.fromEntries(Object.entries(groups).filter(([name]) => !this.locked(name)));
        },

        async save() {
            if (!this.canSave) { return; }
            this.saving = true;
            this.error = '';
            try {
                const resp = await this._send('PUT', '/api/setup', this.requestBody());
                if (!resp.ok) { this.error = await this._errorText(resp); return; }
                this.password = '';
                this.saved = true;
                await this._load();
            } catch (_) {
                this.error = window.AquaI18n.t('admin.error_network');
            } finally {
                this.saving = false;
            }
        },

        _send(method, url, body) {
            return fetch(url, {
                method,
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(body),
            });
        },

        async _errorText(resp) {
            const data = await resp.json().catch(() => ({}));
            return window.AquaI18n.apiError(data, window.AquaI18n.t('admin.error_request_failed', { status: resp.status }));
        },
    };
}
