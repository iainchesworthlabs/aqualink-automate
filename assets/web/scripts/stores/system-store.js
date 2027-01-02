/**
 * System Store — Global system state machine
 *
 * Derives an effective UI state from backend-reported state + WebSocket connectivity.
 *
 * States:
 *   Ready        — system operational, commands allowed
 *   Starting     — backend has not yet discovered equipment
 *   Disconnected — WebSocket connection lost
 *   ServiceMode  — controller is in service mode
 *   TimeoutMode  — controller is in timeout mode
 *   MonitorOnly  — user-toggled read-only mode
 *
 * Priority: ServiceMode, TimeoutMode > Starting > Disconnected > MonitorOnly > Ready
 */
document.addEventListener('alpine:init', () => {
    Alpine.store('system', {
        // Backend-reported state (from SystemStateUpdate WS event)
        backendState: 'starting',
        poolConfiguration: 'Unknown',
        equipmentMode: 'Normal',
        freezeProtectionActive: null,   // null until the panel sends it
        oneTouchButtons: [],            // [{ id, label, is_on }]

        // Client-side flags
        monitorOnly: JSON.parse(localStorage.getItem('monitorOnly') || 'false'),

        // Server info (from /api/version REST response)
        serverStartTime: null,
        uptimeSeconds: null,

        // The user closed the message about Service mode or Timeout mode
        _serviceModalDismissed: false,

        // Device status tracking (from SystemStatusChange events)
        deviceStatuses: [],

        // Formatted server uptime + start time (from /api/version) for display.
        get uptime() {
            const s = this.uptimeSeconds;
            if (s == null) return '';
            const t = window.AquaI18n.t;
            const d = Math.floor(s / 86400), h = Math.floor((s % 86400) / 3600), m = Math.floor((s % 3600) / 60);
            if (d) return t('time.days_hours', { d, h });
            if (h) return t('time.hours_minutes', { h, m });
            return t('time.minutes', { m });
        },
        get startedAt() {
            if (!this.serverStartTime) return '';
            try { return window.AquaI18n.formatDateTime(this.serverStartTime); } catch (_) { return this.serverStartTime; }
        },

        get activeOneTouchLabel() {
            const labels = this.oneTouchButtons.filter(b => b.is_on).map(b => b.label);
            return labels.length ? labels.join(', ') : window.AquaI18n.t('common.none');
        },

        get state() {
            const wsConnected = Alpine.store('ws').connected;

            if (this.backendState === 'service_mode') return 'ServiceMode';
            if (this.backendState === 'timeout_mode') return 'TimeoutMode';
            if (this.backendState === 'starting') return 'Starting';
            if (!wsConnected) return 'Disconnected';
            if (this.monitorOnly) return 'MonitorOnly';
            return 'Ready';
        },

        get commandsEnabled() {
            return this.state === 'Ready' && !Alpine.store('auth').locked;
        },

        get disableReason() {
            const t = window.AquaI18n.t;
            switch (this.state) {
                case 'ServiceMode': return t('system.reason_service');
                case 'TimeoutMode': return t('system.reason_timeout');
                case 'Starting': return t('system.reason_starting');
                case 'Disconnected': return t('system.reason_disconnected');
                case 'MonitorOnly': return t('system.reason_monitor');
                default: return Alpine.store('auth').locked ? t('wallpanels.locked') : '';
            }
        },

        // Somebody works at the controller, which accepts no commands.
        get isInServiceOrTimeout() {
            return this.state === 'ServiceMode' || this.state === 'TimeoutMode';
        },

        get showServiceModal() {
            return this.isInServiceOrTimeout && !this._serviceModalDismissed;
        },

        toggleMonitorOnly() {
            this.monitorOnly = !this.monitorOnly;
            localStorage.setItem('monitorOnly', JSON.stringify(this.monitorOnly));
        },

        dismissServiceModal() {
            this._serviceModalDismissed = true;
        },

        /**
         * Single source of truth for the inferred 'starting' -> 'ready' transition.
         * Called from both this store (SystemStatusChange) and the pool store
         * (initial /api/equipment load) so the inference lives in one place.
         */
        markReadyIfStarting() {
            if (this.backendState === 'starting') {
                this.backendState = 'ready';
                return true;
            }
            return false;
        },

        handleEvent(msg) {
            if (!msg || !msg.type) return;

            if (msg.type === 'SystemStateUpdate') {
                const p = msg.payload;
                if (!p) return;

                // The server also sends the state when it did not change (example: a reconnect).
                if (p.state && p.state !== this.backendState) {
                    this.backendState = p.state;
                    this._serviceModalDismissed = false;
                }
                if (p.pool_configuration) this.poolConfiguration = p.pool_configuration;
                if (p.equipment_mode) this.equipmentMode = p.equipment_mode;
                this.freezeProtectionActive = p.freeze_protection_active ?? null;
                this.oneTouchButtons = p.onetouch_buttons || [];
            }

            if (msg.type === 'SystemStatusChange') {
                const p = msg.payload;
                if (!p) return;
                // Device status transitions: Initializing → Normal
                // When any device reports Normal, system is operational
                if (p.status_type === 'Normal') {
                    this.markReadyIfStarting();
                }

                // Track per-device status for diagnostics
                if (p.source_name && p.status_type) {
                    const key = p.source_name + ':' + (p.source_type || '');
                    const idx = this.deviceStatuses.findIndex(d => d.key === key);
                    const entry = {
                        key,
                        sourceName: p.source_name,
                        sourceType: p.source_type || '',
                        statusType: p.status_type,
                        lastSeen: window.AquaI18n.formatTime(new Date())
                    };
                    if (idx !== -1) {
                        this.deviceStatuses[idx] = entry;
                    } else {
                        this.deviceStatuses = [...this.deviceStatuses, entry];
                    }
                }
            }
        }
    });
});
