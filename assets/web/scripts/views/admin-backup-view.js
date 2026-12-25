/**
 * Administration — Backup tab.
 *
 * The system.admin surface over /api/backup and /api/backup/restore:
 *
 *   GET    /api/backup          -> { pending_restore, last_restore, ... }
 *   POST   /api/backup          { passphrase? } -> the backup file
 *   POST   /api/backup/restore  { backup, passphrase?, keep_schedules_enabled?,
 *                                 confirm? } -> { saved, sections, ... }
 *   DELETE /api/backup/restore  (cancel a restore that waits for a restart)
 *
 * A restore has two steps: the server checks the file and says what it would
 * replace, then the user confirms. The server applies it at its next start,
 * because the running services hold the current state in memory.
 */
function adminBackupView() {
    return {
        loaded: false,
        loading: false,
        error: '',

        pending: null,
        lastRestore: null,

        // Create form.
        passphrase: '',
        confirmPassphrase: '',
        minPassphrase: 12,
        creating: false,
        createError: '',

        // Restore form.
        file: null,              // The parsed backup file.
        fileEncrypted: false,
        restorePassphrase: '',
        keepSchedules: false,
        checked: null,           // The server's answer to the check.
        restoring: false,
        restoreError: '',

        ensureLoaded() {
            if (this.loaded) { return; }
            this.loaded = true;
            this.refresh();
        },

        async refresh() {
            this.loading = true;
            this.error = '';
            try {
                const resp = await fetch('/api/backup');
                if (!resp.ok) { this.error = await this._errorText(resp); return; }
                const data = await resp.json();
                this.pending = data.pending_restore;
                this.lastRestore = data.last_restore;
            } catch (_) {
                this.error = window.AquaI18n.t('admin.error_network');
            } finally {
                this.loading = false;
            }
        },

        // --- Create ---------------------------------------------------------

        get passphraseTooShort() {
            return this.passphrase.length > 0 && this.passphrase.length < this.minPassphrase;
        },

        get canCreate() {
            return !this.creating && !this.passphraseTooShort && this.passphrase === this.confirmPassphrase;
        },

        async create() {
            if (!this.canCreate) { return; }
            this.creating = true;
            this.createError = '';
            let objectUrl = '';
            try {
                const resp = await this._send('POST', '/api/backup', this.passphrase ? { passphrase: this.passphrase } : {});
                if (!resp.ok) { this.createError = await this._errorText(resp); return; }

                const name = /filename="([^"]+)"/.exec(resp.headers.get('Content-Disposition') || '');
                objectUrl = URL.createObjectURL(await resp.blob());

                const anchor = document.createElement('a');
                anchor.href = objectUrl;
                anchor.download = name ? name[1] : 'aqualink-automate-backup.json';
                document.body.appendChild(anchor);
                anchor.click();
                anchor.remove();

                this.passphrase = '';
                this.confirmPassphrase = '';
            } catch (_) {
                this.createError = window.AquaI18n.t('admin.error_network');
            } finally {
                if (objectUrl) { URL.revokeObjectURL(objectUrl); }
                this.creating = false;
            }
        },

        // --- Restore --------------------------------------------------------

        async chooseFile(event) {
            const selected = event.target.files && event.target.files[0];
            this.file = null;
            this.checked = null;
            this.restoreError = '';
            this.restorePassphrase = '';
            if (!selected) { return; }

            try {
                this.file = JSON.parse(await selected.text());
                this.fileEncrypted = !!(this.file && this.file.encryption);
            } catch (_) {
                this.restoreError = window.AquaI18n.t('error.backup_invalid');
            }
        },

        get canCheck() {
            return !!this.file && !this.restoring && (!this.fileEncrypted || this.restorePassphrase.length > 0);
        },

        check() { return this._restore(false); },
        confirmRestore() { return this._restore(true); },

        async _restore(confirm) {
            if (!this.canCheck) { return; }
            this.restoring = true;
            this.restoreError = '';
            try {
                const body = { backup: this.file, keep_schedules_enabled: this.keepSchedules, confirm };
                if (this.fileEncrypted) { body.passphrase = this.restorePassphrase; }

                const resp = await this._send('POST', '/api/backup/restore', body);
                if (!resp.ok) { this.restoreError = await this._errorText(resp); return; }

                if (confirm) {
                    this.clearRestore();
                    await this.refresh();
                } else {
                    this.checked = await resp.json();
                }
            } catch (_) {
                this.restoreError = window.AquaI18n.t('admin.error_network');
            } finally {
                this.restoring = false;
            }
        },

        clearRestore() {
            this.file = null;
            this.fileEncrypted = false;
            this.restorePassphrase = '';
            this.keepSchedules = false;
            this.checked = null;
            this.restoreError = '';
            this.$refs.backupFile.value = '';
        },

        async cancelPending() {
            if (this.restoring) { return; }
            this.restoring = true;
            this.error = '';
            try {
                const resp = await fetch('/api/backup/restore', { method: 'DELETE' });
                if (!resp.ok) { this.error = await this._errorText(resp); return; }
                await this.refresh();
            } catch (_) {
                this.error = window.AquaI18n.t('admin.error_network');
            } finally {
                this.restoring = false;
            }
        },

        // --- Display --------------------------------------------------------

        // The sections that a restore replaces, as translated names.
        sectionNames(sections) {
            return (sections || [])
                .filter((s) => s.outcome === 'done')
                .map((s) => window.AquaI18n.t('admin.backup_section.' + s.name));
        },

        lastRestoreText() {
            if (!this.lastRestore) { return ''; }
            const time = this.formatTime(this.lastRestore.applied_unix);
            return this.lastRestore.success
                ? window.AquaI18n.t('admin.restore_applied', { time, folder: this.lastRestore.previous_state })
                : window.AquaI18n.t('admin.restore_failed', { time, reason: window.AquaI18n.apiError(this.lastRestore, this.lastRestore.error) });
        },

        formatTime(unix) {
            return unix ? window.AquaI18n.formatDateTime(unix * 1000) : '';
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
