/**
 * App — Alpine.js init and hash router
 *
 * Each view may depend on data that changes while it's not visible.
 * When a view becomes active, we trigger a lightweight refresh to
 * ensure stale data doesn't persist (e.g. system went Starting → Ready
 * while the user was on the diagnostics tab).
 *
 * Debounce prevents redundant fetches on rapid tab switching.
 */

// Interval (ms) for the WS-down fallback poll of equipment data.
const EQUIPMENT_FALLBACK_POLL_MS = 30000;

// A device that needs longer than this to show the first view is a slow device.
const SLOW_DEVICE_MS = 1000;

// On a slow device, the views that the page creates before the user opens them, one at a time.
// Diagnostics is not here, because it is the largest view and few users open it.
const PREPARED_VIEWS = ['dashboard', 'detailed', 'schedules', 'settings', 'trends', 'about'];

// The time without a touch or a key before the page creates the next view.
const PREPARE_QUIET_MS = 3000;
// The address of Quick Controls. '#simple' is its old address and must still work.
const QUICK_CONTROLS_HASH = 'quick-controls';

function app() {
    return {
        route: 'dashboard',
        // Views that the user opened. The page creates a view when it first opens, and then keeps it.
        // Without this, a slow device sets up all the views before it can show the dashboard.
        opened: {},
        // The view that the menu shows as active. It changes one picture before `route`.
        selected: 'dashboard',
        _slowDevice: false,
        _prevRoute: null,
        _lastRefresh: 0,
        _refreshDebounceMs: 2000,

        _started: false,

        init() {
            // Set initial route from hash
            this.route = this._getRouteFromHash();
            this.selected = this.route;
            this.opened[this.route] = true;
            this._measureDevice();

            // Listen for hash changes
            window.addEventListener('hashchange', () => {
                this.selected = this._getRouteFromHash();
                // Show the choice in the menu first: to show a view can take half a second on a slow device.
                this._afterPaint(() => this._showSelected());
            });

            this._returnWhenIdle();

            // Gate data fetches + WebSocket on the auth check: with no token
            // configured this resolves immediately (200) and behaves as before;
            // with a token it shows the login overlay until the user authenticates.
            window.addEventListener('auth:ready', () => this._startApp(), { once: true });
            Alpine.store('auth').check().then((ok) => {
                if (ok) this._startApp();
            });
        },

        _showSelected() {
            if (this.route === this.selected) return;
            this._prevRoute = this.route;
            this.route = this.selected;
            this.opened[this.route] = true;
            // Show the view with the data that is present, and then get new data.
            this._afterPaint(() => this._onRouteActivated(this.route));
        },

        // Do the work after the browser has drawn the present state. A hidden page draws nothing, so do not wait there.
        _afterPaint(work) {
            if (document.hidden) work();
            else requestAnimationFrame(() => setTimeout(work));
        },

        _measureDevice() {
            const start = performance.now();
            this._afterPaint(() => {
                this._slowDevice = performance.now() - start > SLOW_DEVICE_MS;
                if (this._slowDevice && this._started) this._prepareViews();
            });
        },

        // To create a view can take seconds on a slow device, so do it before the user opens the view.
        _prepareViews() {
            let timer = null;
            const next = () => {
                clearTimeout(timer);
                timer = setTimeout(() => {
                    const view = PREPARED_VIEWS.find((name) => !this.opened[name]);
                    if (!view) {
                        events.forEach((name) => window.removeEventListener(name, next));
                        return;
                    }
                    this.opened[view] = true;
                    this._afterPaint(() => {
                        this._layOut(view);
                        next();
                    });
                }, PREPARE_QUIET_MS);
            };
            const events = ['pointerdown', 'keydown', 'wheel'];
            events.forEach((name) => window.addEventListener(name, next, { passive: true }));
            next();
        },

        // The first layout of a view needs most of its time, so do it while the view is invisible.
        _layOut(view) {
            const element = document.querySelector(`[data-view="${view}"]`);
            if (!element || this.route === view) return;
            const before = element.style.cssText;
            element.style.cssText = 'position: absolute; inset-inline: 0; visibility: hidden';
            element.getBoundingClientRect();
            element.style.cssText = before;
        },

        // A display that starts with Quick Controls goes back to it when nobody uses it.
        _returnWhenIdle() {
            let timer = null;
            const restart = () => {
                clearTimeout(timer);
                timer = setTimeout(() => {
                    if (Alpine.store('simple').startHere && this.route !== 'simple') this.navigate('simple');
                }, SIMPLE_RETURN_MS);
            };
            ['pointerdown', 'keydown', 'wheel', 'hashchange'].forEach((name) => window.addEventListener(name, restart, { passive: true }));
            restart();
        },

        // Begin live operation. Idempotent: runs once whether triggered by an
        // already-valid session or a successful login.
        _startApp() {
            if (this._started) return;
            this._started = true;
            if (this._slowDevice) this._prepareViews();

            Alpine.store('pool').fetchInitial();
            Alpine.store('ws').connectEquipment();

            // A wall panel shows Quick Controls all day, so get a changed selection or order from the server.
            setInterval(() => {
                if (this.route === 'simple' && !document.hidden && !Alpine.store('simple').needsSetup) {
                    Alpine.store('pool')._fetchDisplayUnits();
                }
            }, SIMPLE_REFRESH_MS);

            // Periodic fallback: re-fetch equipment data when WS is down
            setInterval(() => {
                if (!Alpine.store('ws').connected) {
                    Alpine.store('pool')._fetchEquipment();
                }
            }, EQUIPMENT_FALLBACK_POLL_MS);
        },

        _getRouteFromHash() {
            let hash = window.location.hash.replace('#', '');
            if (hash === QUICK_CONTROLS_HASH) hash = 'simple';
            const valid = ['dashboard', 'detailed', 'diagnostics', 'trends', 'schedules', 'settings', 'about', 'simple'];
            if (valid.includes(hash)) return hash;
            return Alpine.store('simple').startHere ? 'simple' : 'dashboard';
        },

        /**
         * Called when a view becomes active. Triggers a lightweight data
         * refresh so the view shows current data, not stale initial state.
         */
        _onRouteActivated(route) {
            const now = Date.now();
            if (now - this._lastRefresh < this._refreshDebounceMs) return;
            this._lastRefresh = now;

            switch (route) {
                case 'simple':
                case 'dashboard':
                    // Re-fetch equipment state and buttons to pick up
                    // any changes that occurred while on another tab
                    Alpine.store('pool')._fetchEquipment();
                    Alpine.store('pool')._fetchButtons();
                    break;

                case 'diagnostics':
                    // Stats WS lifecycle is managed by the diagnostics view
                    // (initChart/destroyChart). But we re-fetch version info
                    // so uptime is current.
                    Alpine.store('pool')._fetchVersion();
                    break;

                case 'about':
                    // Refresh version + equipment version so the About page shows
                    // live data even if the initial load raced the app's startup.
                    Alpine.store('pool')._fetchVersion();
                    Alpine.store('pool')._fetchEquipment();
                    break;
            }
        },

        navigate(route) {
            window.location.hash = '#' + (route === 'simple' ? QUICK_CONTROLS_HASH : route);
        },

        isRoute(route) {
            return this.selected === route;
        }
    };
}
