# Usage, HTTP API and WebSocket protocol

*For pool owners running a release build who want to control or monitor the system over HTTP. The machine-readable companion is [swagger.yaml](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/assets/web/api/swagger.yaml); CLI flags live in the [Configuration reference](configuration.md); building from source lives in [INSTALL.md](INSTALL.md).*

This document covers how to run the application, the built-in web UI, the complete HTTP REST API, and the WebSocket protocol the UI uses for live updates. Routes are documented as the code registers them today — the same source of truth `swagger.yaml` is generated against.

## Contents

- [Quickstart: first run](#quickstart-first-run)
- [The web UI](#the-web-ui)
- [Security model](#security-model)
- [HTTP API conventions](#http-api-conventions)
- [Route reference by tag](#route-reference-by-tag)
- [Key request and response examples](#key-request-and-response-examples)
- [WebSocket protocol](#websocket-protocol)
- [Prometheus metrics](#prometheus-metrics)
- [Viewing the API spec](#viewing-the-api-spec)

## Quickstart: first run

The application talks to the AquaLink panel over RS-485 — either a local serial port or a remote serial bridge — and serves a web UI plus REST/WebSocket API. Pick the connection that matches your hardware.

**Connect to a local serial port.** Use this when the RS-485 adapter is plugged into the machine running the app.

```bash
# Linux: an FTDI/CH340-style USB RS-485 adapter shows up as /dev/ttyUSB0
aqualink-automate --serial-port /dev/ttyUSB0
```

```powershell
# Windows: the adapter shows up as a COM port
aqualink-automate.exe --serial-port COM3
```

**Connect to a remote serial bridge.** Use this when the panel is wired to a networked RS-485-over-TCP device (for example a Brainboxes or other RFC 2217 gateway). Pass `--rfc2217` when the bridge speaks the RFC 2217 control protocol.

```bash
aqualink-automate --remote-serial-port 192.168.1.50:9001 --rfc2217
```

**Open the web UI.** The web server binds to `127.0.0.1` by default — reachable only from the same machine. To reach it from your LAN, bind a routable address and choose a port:

```bash
aqualink-automate --serial-port /dev/ttyUSB0 --address 0.0.0.0 --http-port 8080
# Then browse to http://<host-ip>:8080/
```

**Security:** The bind address defaults to `127.0.0.1` and authentication is off by default. Binding to `0.0.0.0` exposes an unauthenticated control surface to your whole network. Turn on a bearer token (see [Security model](#security-model)) before exposing the server, and prefer HTTPS. See the [Configuration reference](configuration.md) for `--address`, `--http-port`, and TLS options.

**Set up in the web UI.** You can also start the application without a serial option, and open the web UI. If there is no connection to a controller, the setup opens by itself. It lists the serial ports, listens on a port to find out if the controller is there, and saves the connection, control, MQTT, history and schedules. The test only listens. The application sends messages to the controller only if you select **Monitor and control**. Restart the application to use the saved setup. You can open the setup again from the Settings page.

![The setup, after a successful connection test](assets/webui-setup.png)

Options on the command line win over the setup, and the setup shows them as read-only. In the Home Assistant add-on, change the connection in the add-on options. See [Saved settings](configuration.md#saved-settings) and the [Setup routes](#setup).

CLI flags and the optional config file share names: a config-file key is the option's long name without the leading dashes (for example the flag `--http-port` is the key `http-port`).

## The web UI

The UI is a static single-page application built on Alpine.js. The server ships it from the document root (override with `--doc-root`), and your browser drives everything from there — there is no server-side rendering.

On load the page:

1. Loads the vendored `alpine.min.js` and Chart.js (vendored as `chart.umd.min.js`) — no external CDN.
2. Calls `auth.check()`, which issues `GET /api/auth/check`. A `200` means you are allowed in (either auth is disabled or your stored token is valid); a `401` shows the login screen.
3. Runs `fetchInitial` (a batch of REST reads) to paint the current state, then opens the live WebSocket connections.
4. Falls back to polling REST every 30 seconds whenever the WebSocket is down, so the UI keeps updating even if the live channel drops.

The WebSocket client opens `/ws/equipment` and `/ws/equipment/stats`, matching the page protocol (`ws://` for HTTP, `wss://` for HTTPS). It reconnects with exponential backoff from 1 s up to 30 s. When a token is stored it is attached as the `['aqualink', 'bearer.<token>']` WebSocket subprotocols.

Beyond the main dashboard (pictured in the [README](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/README.md)), the UI includes a Trends view over the recorded history (`--history-db`) with [estimated energy use](#energy), a Schedules view for the app scheduler (`--schedules-file`), and a Settings view combining per-browser appearance options with server-side system preferences:

![The Trends view — temperature, water-chemistry, and equipment-runtime history](assets/webui-trends.png)

![The Schedules view — app-managed schedules with a list/timeline toggle](assets/webui-schedules.png)

![The Settings view — appearance (theme, accent, language, units) and server-side system preferences](assets/webui-settings-language.png)

### Energy

The app estimates electricity use as run time multiplied by rated watts. Nothing is read from or sent to the equipment for this. It needs a history database (`--history-db`), where the totals are kept.

Under **Settings → Energy**, enter the rated watts of each device and, if you want costs, a currency and a rate per kWh. Peak and off-peak rates can be added by day and time; the first one that matches applies, and a rate whose end is at or before its start runs past midnight. The dashboard then shows the current draw and today's use, and the Trends view shows each of the last 30 days with its devices.

![The energy card in the Trends view, with one bar per day and the devices of the selected day](assets/webui-energy.png)

Points to know when reading the figures:

- They are estimates. A device that draws a varying load, such as a variable-speed pump, a heater or a chlorinator, does not use its rated watts all the time.
- Time that the app did not observe is not counted: when it was not running, when the bus was silent, or while the state of a device was unknown. Such a day is marked, and its real use may be higher.
- The filter pump's state comes from the OneTouch or iAqualink emulation. With only the serial adapter (RSSA) emulated, the app does not see it, so the pump records no energy.
- A new tariff or new rated watts apply from then on. Earlier days are not recalculated.
- `--history-retention-days` does not remove energy totals.

### Languages

The web UI ships in nine languages — English, German, Spanish, French, Arabic, Hebrew, Japanese, Simplified Chinese, and Yiddish — selected under **Settings → Appearance → Language** (the available languages are also listed on the About page). By default the UI follows the browser's language; an explicit choice is stored locally for instant boot and mirrored to the server under `preferences.ui.locale`, so it follows you across devices.

Right-to-left languages (Arabic, Hebrew, Yiddish) mirror the layout automatically, and numbers, dates, and temperatures format per the active locale — Arabic renders Eastern Arabic-Indic digits, and temperatures follow the °C/°F display-units preference everywhere, including the Trends charts.

![The dashboard in Arabic — the layout mirrors right-to-left and numbers render as Eastern Arabic-Indic digits](assets/webui-dashboard-arabic-rtl.png)

Translations live in plain-text catalogs and are easy to contribute — see [Contributing translations](CONTRIBUTING.md#contributing-translations) for the workflow and [docs/i18n.md](i18n.md) for the mechanics.

### About, licence and third-party notices

The **About** page shows the build (version, commit, homepage), the licence the application is released under — the GNU General Public License v3.0, naming `LICENSE.txt` and linking to the source code — and its copyright line, followed by the equipment's reported firmware and the languages the UI ships in:

![The licence and copyright rows on the About page — the GNU General Public License v3.0 with a link to the source code, and the copyright line](assets/webui-about-licence-line.png)

Below those, a **Licences** section lists everything the web UI includes from other projects: the bundled fonts (Bricolage Grotesque, Hanken Grotesk, Noto Sans Arabic and Noto Sans Hebrew, under the SIL Open Font License 1.1), the vendored scripts (Alpine.js, Chart.js, chartjs-adapter-date-fns with the date-fns it bundles, and QRCode.js, all MIT) and the Feather icon paths (MIT). Each entry carries its version, copyright line and a link to its licence, and the full licence texts expand in place:

![The About page's Licences card — every bundled font, script and icon set with its copyright line and licence, and the SIL Open Font License text expanded](assets/webui-about-licences.png)

The list is rendered from one data file, `assets/web/scripts/config/third-party-notices.js`, so a notice is written once. When you vendor a new library or font, add its entry there in the same change; `e2e/about-licences.spec.ts` fails if a file under `assets/web/vendor/` or a font family declared in `fonts.css` has no entry.

### Responsive layout

The UI is a single responsive web app — there is no separate mobile build or native app. The same page reflows across three viewport bands, and the navigation adapts to match:

| Width | Band | Navigation |
|---|---|---|
| `< 640px` | Phone | A fixed **bottom tab bar** (Dashboard · Trends · Schedules · More); secondary destinations live behind **More**, which opens a bottom sheet — a grouped menu with per-row icons, drill-in chevrons, and toggle switches for dark mode and monitor-only mode. |
| `640–1023px` | Tablet | The inline links collapse behind a **hamburger** button that opens a nav drawer. |
| `≥ 1024px` | Desktop | The full **inline navigation** in the top bar. |

On phones the dashboard reorders and consolidates itself around what you act on most: a condensed Pool/Spa/Air temperature header; equipment as two-up **tap-tiles** (tap to toggle; a tile fills with the accent colour when its device is on); the heater rows with the temperature-setpoint steppers folded in beneath them; and the water chemistry collapsed into a single card — pH, ORP and salt as an accent-striped row with the salt-water generator output and controls below. The top bar condenses to one row (brand, live/ready status, alerts), with the theme and other toggles moving into the **More** sheet. Tablet portrait keeps the richer multi-column card grid — circular chemistry dials, a standalone setpoints card — under the hamburger; tablet landscape and desktop use the full inline layout. Modals become full-width bottom sheets on phones and centred dialogs on wider screens. On compact layouts the dense **Diagnostics** page also collapses to the essentials (System Health, serial-port utilisation, bandwidth, message errors, communication latency); the heavier power-user sections — device list, message statistics, MQTT broker, log levels and serial recording — fold behind a **Show advanced diagnostics** disclosure, while desktop keeps the full page.

<p align="center">
  <img src="assets/aqualink-automate-mobile-dashboard.png" alt="The dashboard on a phone — condensed temperature header, equipment tap-tiles, and a bottom tab bar" width="300">
  &nbsp;&nbsp;
  <img src="assets/aqualink-automate-tablet-dashboard.png" alt="The dashboard on a tablet in portrait — multi-column card grid behind a hamburger menu" width="440">
</p>

The layout is regression-tested at every band by `e2e/responsive.spec.ts`, which asserts the correct navigation pattern, no horizontal overflow, RTL mirroring, and dark-mode heading contrast across the phone/tablet/desktop viewports.

## Security model

Authentication is **opt-in** and **off by default**. With no token configured the server behaves exactly as an open, unauthenticated service — every route is reachable without credentials.

To require authentication, set a bearer token via `--api-auth-token <token>` (config key `api-auth-token`). When a token is configured:

- **Registered routes** (everything under `/api`, plus `/metrics`) and any **unmatched `/api/*` path** require an `Authorization: Bearer <token>` header. The token is compared in constant time. A missing or wrong token returns `401 Unauthorized`. An unknown `/api/*` path answers `401` (not `404`) so the existence of routes is not leaked.
- **Static assets are intentionally served without authentication.** This is deliberate: the browser must be able to load `index.html`, scripts, and CSS to render the login screen before the user has a token.
- **`GET /api/health` is intentionally served without authentication.** The liveness probe must be reachable by a container/orchestrator health check without baking in the operator's token. It returns only `{"status":"ok","uptime_seconds":N}` — no sensitive data. The richer `GET /api/health/detailed` is **not** exempt: it exposes internal subsystem state and is gated by the bearer-token policy like every other route.
- **WebSocket upgrades are gated by the same policy.** Browsers cannot set an `Authorization` header on a WebSocket upgrade, so the token rides in the `Sec-WebSocket-Protocol` header as a `bearer.<token>` entry alongside the `aqualink` marker (for example `Sec-WebSocket-Protocol: aqualink, bearer.<token>`). On success the handshake echoes back the `aqualink` subprotocol.

Two further hardening layers are built into the routing layer and are exposed via CLI flags / config keys (see the [Configuration reference](configuration.md)):

- **Origin allow-list.** Set one or more allowed origins with the repeatable `--api-allowed-origin` flag (config key `api-allowed-origin`). When at least one origin is configured, a request or WebSocket upgrade whose `Origin` header is not on the list is rejected with `403 Forbidden`.
- **CSRF header.** Enable `--api-require-csrf-header` (config key `api-require-csrf-header`) so that state-changing methods (`POST`, `PUT`, `DELETE`, …) must send an `X-Requested-With` header or they are rejected with `403 Forbidden`. This check does not apply to the WebSocket upgrade, which is always a `GET`.

**Security:** A token over plain HTTP travels in cleartext. Pair `--api-auth-token` with HTTPS (see the TLS options in the [Configuration reference](configuration.md)) whenever the server is reachable beyond `localhost`.

### Identity system (`--auth-mode`)

Beyond the shared token, an opt-in identity system is available (design: [auth-redesign.md](auth-redesign.md); enforcement model: [SECURITY.md](SECURITY.md)). With `--auth-mode enabled`, every request resolves to a *subject*, and each route declares the **entitlement action** it requires — drawn from the v1 vocabulary in [auth-redesign.md §4](auth-redesign.md) (`equipment.view`, the `equipment.control.*` family, `schedules.view`/`schedules.edit`, `diagnostics.view`, `prefs.self`, `system.admin`) — which a default-deny policy engine checks on every request; routes with per-resource grain (e.g. `POST /api/equipment/buttons/{button_id}`) are checked against the specific resource id in the path, so selector-scoped grants like `equipment.control.aux:AUX3` are enforced by the router. A denied request answers `401` when the subject is anonymous and `403` when it is authenticated but not entitled; an unknown `/api/*` path still answers `401` for an unauthenticated subject (no route enumeration). When `--auth-mode enabled`, the legacy `--api-auth-token` shared-token check is superseded — bearer credentials are interpreted by the subject resolver instead. The login and administration flows are fully implemented: username/password sessions with refresh rotation ([Sessions](#sessions-slice-2)), guest browsing and kiosk PIN elevation ([Guest mode](#guest-mode)), and user/group/entitlement/API-key management ([Administration](#administration)). Anonymous callers carry the built-in Guest group's entitlements — empty by default, deny until granted.

## HTTP API conventions

- **Base paths.** Application routes live under `/api`. Two endpoints are exceptions: `GET /metrics` lives at the **root** (not under `/api`), and the web UI / static assets are served from `/`.
- **No caching of dynamic responses.** Every registered (dynamic) route response is stamped `Cache-Control: no-store`. Static assets are not, so they cache normally.
- **Request body limit.** HTTP request bodies are capped at **10000 bytes**. A larger body is answered `413` (code `request_too_large`) and the connection is closed. `POST /api/backup/restore` accepts up to 16 MiB, but only from a subject with `system.admin`.
- **Connection limits.** The server accepts at most **1000** concurrent HTTP connections and applies a **30-second** per-operation idle timeout.
- **Method dispatch.** Each route dispatches on the HTTP method. An unsupported method returns `405 Method Not Allowed`. Some routes return a bare `405`; others (the diagnostics routes) return `405` with a JSON body such as `{"error":"Method not allowed. Use GET."}`.
- **Content types.** JSON responses use `application/json`. Validation and method errors are usually `text/plain` or a small JSON `{"error":"..."}` object, depending on the route (noted per route below).

**Note:** In replay/dev mode the system has no live serial adapter, so command (`POST`) routes commonly answer `503` while `PoolConfiguration` is `Unknown`. This is a documented, accepted outcome — treat it as "not ready", not a server fault.

## Route reference by tag

All routes below are registered in a single block when the web server is enabled. URLs are compile-time constants.

### Health

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/health` | `200` `{"status":"ok","uptime_seconds":N}` | **Liveness** probe for Docker/Kubernetes health checks. **Always unauthenticated** (reachable without the bearer token even when `--api-auth-token` is set); carries no sensitive data. The Docker image ships a `HEALTHCHECK` that polls it. |
| GET | `/api/health/detailed` | `200` JSON / `503` when not ready | **Readiness + diagnostics**: overall readiness, uptime, version, and per-subsystem checks (configuration + equipment validation, equipment count, serial link, MQTT connectivity). The serial check reads `disconnected` when the connection is lost and `no_data` when it is connected but nothing arrived for 30 seconds; it does not change the status code. Returns `200` once the pool configuration is known, `503` while still starting. **Subject to the bearer-token policy** (it exposes internal state). Serial/protocol counters are not duplicated here — see `/metrics`. |

### Version

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/version` | `200` JSON | App + build metadata and uptime. `git_info.uncommitted_changes` is the build-time working-tree state and means a **tracked source file differed from the commit** — it deliberately ignores exec-bit-only changes, untracked build artifacts, and the bootstrapped `deps/vcpkg` submodule, so a CI-released binary reports `false`. |

### Equipment

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment` | `200` JSON | Full state block (temperatures, chemistry, configuration, devices, stats, version). |
| GET | `/api/equipment/devices` | `200` JSON | Devices grouped as `auxillaries`, `heaters`, `pumps`. |
| GET | `/api/equipment/version` | `200` JSON | `fields[]`, `model_number`, `fw_revision`. |
| POST | `/api/equipment/circulation` | `200` JSON | Set circulation mode (`pool`/`spa`/`spillover`). `400` (bad value), `409` (a capable controller is still applying an earlier command -- retry shortly), `503` (no dispatcher / no commandable controller). POST-only; non-`POST` returns a bare `405`. |
| GET | `/api/equipment/commands/{command_id}` | `200` JSON | What became of an accepted command (see [below](#what-happened-to-an-accepted-command)). `404` (`code: "unknown_command"`) when the id is unknown. GET-only; other methods return a bare `405`. |
| POST | `/api/equipment/heater` | `200` JSON | Enable/disable a heater by body of water (`pool`/`spa`/`solar`). `400` (bad value), `409` (controller busy -- retry shortly), `503` (no dispatcher / no commandable controller). POST-only; non-`POST` returns a bare `405`. |

### Buttons

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment/buttons` | `200` JSON | List of buttons with `controllable` flag. |
| POST | `/api/equipment/buttons` | `200` empty `text/html` | Placeholder (no-op). |
| GET | `/api/equipment/buttons/{button_id}` | `200` JSON | `503` (system not ready), `404` (bad/unknown id). |
| POST | `/api/equipment/buttons/{button_id}` | `200` JSON (toggled) | `503`, `409` (controller busy -- retry shortly), `404`, `422`, `400` (see below). |
| GET | `/api/equipment/aux-slots` | `200` JSON | `slots[]` — one row per addressable aux id (up to 32, bounded to the detected model once known), merging live device state with the presence/label overrides. Backs the Settings "Device Names" table's "Other aux slots" tab. |
| PUT | `/api/equipment/aux-slots/{aux_id}` | `200` JSON (updated slot) | Set/clear an aux's presence override (`"auto"`\|`"present"`\|`"absent"`) — an operator override of live *detection*, not a relay on/off control. `400` (bad body/value), `404` (unknown aux id), `503` (preferences unavailable). Requires `system.admin`. Reconciles the live device graph before responding, so REST/WS/MQTT/HA all reflect it immediately. |

### Devices

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/equipment/iaq` | — | POST only (see Setpoints/commands). |
| POST | `/api/equipment/iaq` | `200` JSON | `select_button` (0..255). `503` no dispatcher / no commandable device, `409` controller busy (retry shortly), `400` bad value. |
| GET | `/api/equipment/spaside-remotes` | `200` JSON | `remotes`, `assignments`, `requested`. |
| POST | `/api/equipment/spaside-remotes` | `200` JSON | `press` / `assign` actions (see below). |

### Setpoints

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment/setpoints` | `200` JSON | `pool_setpoint`, `spa_setpoint`. |
| POST | `/api/equipment/setpoints` | `200` JSON | `400` (bad value), `409` (a capable controller is still applying an earlier command -- retry shortly), `503` (no dispatcher / no commandable controller), `500` (dispatch failed for any other reason). |
| POST | `/api/equipment/chlorinator` | `200` JSON | `400` (bad body), `409` (a capable controller is still applying an earlier chlorinator command -- retry shortly), `503` (no dispatcher / no commandable chlorinator). |

### Diagnostics

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/diagnostics/emulated-devices` | `200` JSON | Per-device diagnostics array (emulated). |
| GET | `/api/diagnostics/actual-devices` | `200` JSON | Per-device diagnostics array (bus-discovered). |
| GET / POST | `/api/diagnostics/logging` | `200` JSON | GET returns channels + levels; POST sets a level. |
| GET | `/api/diagnostics/options` | `200` JSON | `options[]` of `{name, short_name, description}`. |
| GET | `/api/diagnostics/mqtt` | `200` JSON | `enabled` + MQTT connection diagnostics. |
| GET | `/api/diagnostics/matter` | `200` JSON | `enabled` + Matter sidecar status (cached). |
| GET / POST | `/api/diagnostics/aux-rediscovery` | `200` JSON | GET returns `{in_progress, last_cleared_count}`; POST clears every auto-detected auxiliary (sparing any forced Present) and starts a fresh discovery crawl. `409` a crawl is already in progress or the controller isn't active; `503` no OneTouch controller registered. POST requires `system.admin`. |
| GET / POST | `/api/diagnostics/recording` | `200` JSON | GET returns `{recording, file, bytes}`; POST starts/stops. `400` bad body / rejected filename; `409` already/not recording; `503` no recorder (dev-mode/replay). |
| GET | `/api/diagnostics/recording/captures` | `200` JSON | `captures[]` of `{name, bytes, modified}` — the finished captures on the server, newest first. |
| GET | `/api/diagnostics/recording/captures/{filename}` | `200` file | Downloads one capture (`Content-Disposition: attachment`). `400` rejected filename; `404` unknown capture; `413` larger than the 64 MiB download limit. |
| GET / POST | `/api/diagnostics/profiling` | `200` JSON | GET reports `{enabled, running, backend, available}`; POST controls it (`start`/`stop`/`select`). `400` (bad body), `409` (no backend in this build), `503` (no controller). |

Non-`GET` requests to the read-only diagnostics routes return `405` with a JSON body.

**Captures.** A recording started through `POST /api/diagnostics/recording` is written into the server's capture directory (`--capture-directory`, default `<cwd>/captures`). The client-supplied `filename` must be a bare `*.cap` basename and is jailed into that directory; the download route applies the **same** jail to its `{filename}`, so neither endpoint can reach a file elsewhere on the host. Only basenames are ever reported — the server-side directory is not disclosed. The listing reports only what the download route would serve (regular files, never symlinks), and `modified` is seconds since the Unix epoch. All three routes require `diagnostics.view` for `GET` (`system.admin` for the recording `POST`), like every other diagnostics route. See [Serial record / replay](RECORD_REPLAY.md).

### History

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/alerts` | `200` JSON | `405` if not `GET`. |
| GET | `/api/alerts/webhook` | `200` JSON | Result of the latest webhook delivery: `pending` and `last_delivery` (`ts`, `ok`, `http_status`, `error`). Requires `system.admin`. |
| POST | `/api/alerts/webhook` | `202` | Sends a test notification. `409` when no webhook URL is set. Requires `system.admin`. |
| GET | `/api/history/series` | `200` JSON | `503` when history is disabled; `404` unknown key; `400` if `to` < `from`. |
| GET | `/api/history/export` | `200` CSV | As above; `400` without a `key` or with an unknown `resolution`; `413` for more than 200,000 rows. |
| GET | `/api/energy` | `200` JSON | `503` when history is disabled; `400` bad date range. See [Energy](#energy). |

### Schedules

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/schedules` | `200` array | `503` when scheduler disabled. |
| POST | `/api/schedules` | `201` JSON | `400` invalid body, or an enabled one-off whose time has passed; `503` disabled. |
| GET | `/api/schedules/{uuid}` | `200` JSON | `404` unknown; `503`; `400` missing uuid. |
| PUT | `/api/schedules/{uuid}` | `200` JSON | `400`, `404`, `503`. |
| DELETE | `/api/schedules/{uuid}` | `204` | `404`, `503`. |
| POST | `/api/schedules/{uuid}/promote` | `200` `{status:"queued", schedule}` | `404` unknown; `409` panel busy (retry shortly), or `reason` `promotion_pending` / `already_on_controller`; `422` no on/off complement, a disabled schedule, a non-button action or a schedule that is not weekly; `400` not representable (`blockers[]`); `503`. |
| GET | `/api/controller/schedules` | `200` `{status, active_group, auto_switch, revision, schedules[]}` | `503` when the store is unavailable. |
| POST | `/api/controller/schedules/refresh` | `200` `{status:"queued", command_id}`: a panel reads the programs again; poll `GET` until `revision` goes up | `409` panel busy (retry shortly); `503` no panel can read them. |
| POST | `/api/controller/schedules` | `200` `{status:"queued", schedule}` | `400` bad body / not representable (with `blockers[]`); `409` writer busy (retry shortly); `503` no writer. |
| PUT | `/api/controller/schedules/{id}` | `200` `{status:"queued", schedule}` | `404` unknown id; `400` bad body / not representable (with `blockers[]`) / changed `target`; `409` writer busy (retry shortly); `503` no writer. |
| DELETE | `/api/controller/schedules/{id}` | `200` `{status:"queued"}` | `404` unknown id; `409` writer busy (retry shortly); `503` no writer. |
| POST | `/api/controller/schedules/{id}/adopt` | `200` `{status:"queued", command_id, schedules[]}`: saved as two app schedules, controller copy being deleted | `403` not entitled to control the device; `404` unknown id; `409` panel busy (retry shortly); `422` on and off times are equal; `500` could not save; `503` no scheduler or writer. |

A schedule comes due in one of four ways:

| Kind | Fields |
|---|---|
| Weekly | `days_of_week` and `time_local` at the top level, no `trigger`. |
| One-off | `trigger: {type: "once", date, time_local}`. It is disabled when it runs. If the app was not running, it still runs up to 10 minutes late. |
| Sunrise or sunset | `trigger: {type: "sun", event, offset_minutes, days_of_week}`. `event` is `sunrise` or `sunset`, and `offset_minutes` is -360 to 360. |
| Threshold | `trigger: {type: "threshold", reading, op, value, unit, margin, hold_minutes}`. It runs once when the reading passes the value and stays there for `hold_minutes` (default 5). It can run again after the reading goes back by `margin` (default 1 degree or 100 ppm). |

Any schedule can also have `conditions`, an array of up to 8 comparisons that must all be met when it comes due, for
example `{reading: "air_temp", op: "above", value: 18, unit: "C"}`. The readings are `air_temp`, `pool_temp` and
`spa_temp` (unit `C` or `F`) and `salt` (unit `ppm`). A weekly schedule with conditions carries its `days_of_week` and
`time_local` in `trigger: {type: "weekly", …}`.

When a reading is missing, stale, or from a body of water that is not circulating, a condition counts as not met and
a threshold does not run. The first reading after the app starts, or after an edit, never runs a threshold schedule. Salt has
no age check: the app keeps using the last level the chlorinator reported.

A schedule has one `action`, or is a scene with up to 10 `actions`. Action types:

| Type | Field |
|---|---|
| `button_on`, `button_off`, `button_toggle` | `target`: device label |
| `pool_setpoint`, `spa_setpoint` | `value`: 1 to 104 |
| `chlorinator_percent` (pool), `spa_chlorinator_percent` | `value`: 0 to 100 |
| `chlorinator_boost_on`, `chlorinator_boost_off` | none |
| `heater_on`, `heater_off` | `target`: `pool`, `spa` or `solar` |
| `circulation_mode` | `target`: circulation mode |

Heater and circulation actions need the RS serial adapter connection; without it the result is `no_controller`.

`button_on` and `button_off` for a heater or a separate spa pump need an emulated OneTouch, or an iAqualink panel that shows the button. The RS serial adapter does not send them. The OneTouch reads the state on the panel first, and presses only when it must change.

A scene sends its actions in order. Each action waits until the controller has accepted the one before, and has its own
5 minute retry period. If the controller refuses an action, the scene stops there, and nothing already sent is undone.
Conditions are checked before the first action only.

Sunrise and sunset need the pool's `location` (`{latitude, longitude}`) in the preferences, or **Settings →
System preferences** in the web UI. The app calculates the times itself, to within about a minute, and sends the
location to no other service. Anyone who can read `/api/preferences` can read the location.

`next_run_local` is the next time a schedule comes due, in the server's local time. It is null when the schedule
is disabled or has no next time. All schedule times use the server's time zone, so set the time zone of a container.

A schedule that has come due carries a read-only `last_result`: `{status, at, reason?, action?}`, where `at` is
unix seconds and `action` is the position of the action in a scene that the status is about. The schedule list in the web UI shows it as the last run.

| `status` | Meaning |
|---|---|
| `accepted` | A controller accepted the command. The result is not known yet. |
| `applied` | The panel reported the requested state. |
| `unconfirmed` | The command was sent, but the panel did not report the requested state (see [What happened to an accepted command](#what-happened-to-an-accepted-command)). |
| `retrying` | Every capable controller was busy. The app tries again every 5 seconds for up to 5 minutes. |
| `busy` | The controllers stayed busy for the full 5 minutes, so the command was not sent. |
| `suppressed` | The panel was in service or time-out mode. The run is skipped, not postponed. |
| `superseded` | A later schedule commanded the same equipment while this one was still waiting. |
| `missed` | A one-off schedule was more than 10 minutes late, because the app was not running. |
| `skipped` | A condition was not met (`condition_not_met`) or its reading was not available (`reading_unavailable`). |
| `failed` | The command was refused, or was accepted but not sent (`not_sent`). For a refused command, `reason` is one of `device_not_found`, `no_controller`, `unknown_equipment_type`, `invalid_value`. |

For a scene, the result is that of its worst action. If the app restarts, or the schedule is edited, before the result is known, the status stays `accepted`.

App-side schedules (`/api/schedules`) are point actions the app fires; controller
schedules (`/api/controller/schedules`) are the controller's own built-in
on→off programs, reported as spans. `status` is `available`,
`pending_capture` (no panel has shown the programs yet), or `unsupported` (no
connected panel can read them). An emulated AqualinkTouch reads them once at
start-up and on request (`/refresh`); a OneTouch lists each program when its
screen shows it. `revision` goes up with each reading. The controller keeps
two program groups (A/B) with only one active; `active_group` names it and each
entry carries its `group`. `auto_switch` says whether the controller changes the
active group by date (`null` until a panel has shown its Program Group page). Only the active group's schedules are observable on
the wire. **Writing** a controller program (POST create / DELETE) drives a capable
panel's Program menu over RS-485 and is **asynchronous** — a `200` means the write
was *queued*, so poll GET to observe the result. An edit cannot move a program to
another equipment. A OneTouch edits or deletes only the program its screen shows, so
when an equipment has several programs a request for another one is abandoned and
logged, not applied to the wrong program. Only a controller-representable
span is accepted; an infeasible one is rejected `400` with stable `blockers` codes
(the same `Scheduling::CheckControllerCandidate` predicate used for promotion). The
web UI merges both sources into one timeline. See
[schedules-design.md](schedules-design.md) for the two-tier model and
[iaq_schedule_protocol.md](iaq_schedule_protocol.md) for the wire decode.

### Preferences

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/preferences` | `200` JSON | `503` when the service is unavailable. |
| PUT | `/api/preferences` | `200` JSON | `400` (invalid JSON or apply failure), `503`. The opaque `ui` object merges shallowly at its top level (a `ui.*` value of null deletes that key) so independent UI features never clobber each other's keys. `aux_presence_overrides` (aux-id -> `"present"`\|`"absent"`) reconciles the live device graph immediately on apply, same as `PUT /api/equipment/aux-slots/{aux_id}` (the friendlier single-slot entry point). |

### Metrics

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/metrics` | `200` `text/plain` | Prometheus exposition. Lives at the **root**, not under `/api`. |

### Authentication

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/auth/check` | `200` `{"authenticated":true}` | Only reached when already authorized or auth is disabled; the routing layer answers `401` upstream otherwise. |
| GET | `/api/auth/me` | `200` JSON | The resolved subject for the calling request: `posture` (`"disabled"`/`"enabled"`), `id`, `username` (human-readable name — the local account's username or an API key's label; empty when the provider has no natural name, fall back to `id`), `authenticated`, `provider`, `groups[]`, `entitlements[]` — the SPA's single source of truth for gating affordances (enforcement stays server-side). Declares **no entitlement requirement**, so with `--auth-mode enabled` an anonymous/guest caller can always probe its own scope. With auth-mode disabled the subject is root-anonymous and `entitlements` is empty (everything is permitted by posture, so nothing is enumerated). |

#### Sessions (Slice 2)

These routes exist only when `--auth-mode enabled`. They open, renew and end sessions; all of them declare **no entitlement requirement** (they are how a subject acquires or drops a credential), so the router gate is open — enforcement is by the credential in the body.

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| POST | `/api/auth/login` | open | Verify `{username, password}`; on success return `{access_token, refresh_token, session_id, token_type:"Bearer"}`. `401` on bad credentials; `429` (`Retry-After: 900`) when the account is locked out after repeated failures. Argon2id runs off the kernel thread. |
| POST | `/api/auth/refresh` | open | Exchange `{refresh_token}` for a fresh `{access_token, refresh_token}` pair (single-use rotation). `401` when invalid/expired, or when a rotated-out token is replayed (the session is then revoked). |
| POST | `/api/auth/logout` | open (`everywhere` needs auth) | Revoke the session for `{refresh_token}`; always answers `204` (never discloses whether the token was live). With `{"everywhere":true}` it revokes **every** session for the caller and bumps `tokver` — this variant requires an authenticated subject (`401` otherwise). |
| POST | `/api/auth/setup` | open | First-run only: create the first administrator from `{username, password}` when the user store is empty. `201` on success; `403` once setup has already been completed (self-sealing); `400` on a weak password (min 12) or missing fields. |
| POST | `/api/auth/pin` | open | **Kiosk PIN elevation** (guest mode): verify `{pin}` and, on success, return a `{access_token, refresh_token, session_id, token_type:"Bearer"}` session in the admin-configured target group. `401` on a wrong/disabled PIN (one indistinguishable error); `429` (`Retry-After: 900`) when the PIN endpoint is locked out. Argon2id runs off the kernel thread. |
| POST | `/api/auth/proxy` | open | **Sign-in through a reverse proxy.** Exists only with `--auth-provider-proxy`. No body: exchanges the identity headers added by a trusted proxy for a `{access_token, refresh_token, session_id, token_type:"Bearer"}` session. `401` when the request does not come from a trusted proxy, or the user header is missing, repeated or longer than 256 characters; `403` when the account is disabled or cannot be created (no administrator exists yet). See [SECURITY.md](SECURITY.md#sign-in-through-a-reverse-proxy). |
| POST | `/api/auth/oidc/start` | open | **Sign-in through OpenID Connect.** Exists only with `--auth-provider-oidc`. No body: returns `{authorization_url, state}`. The client keeps `state`, then sends the browser to `authorization_url`. `502` when the provider cannot be reached or is not set up correctly; the log says why. |
| POST | `/api/auth/oidc/finish` | open | Exchange the `{code, state}` that the provider sent back for a `{access_token, refresh_token, session_id, token_type:"Bearer"}` session. The client **must** first check that `state` is the one it kept; otherwise an attacker could sign the user in to the attacker's account. `401` when the sign-in is unknown, expired, already used or refused by the provider; `403` when the account is disabled or cannot be created. |

### Guest mode

`/api/auth/me` additionally reports `kiosk_enabled` so the login screen can offer PIN entry, and `proxy_sign_in`, which is true when `POST /api/auth/proxy` would accept this request's headers. `oidc_enabled` is true when sign-in through OpenID Connect is available. Guest browsing is governed entirely by the built-in **Guest** group's entitlements (edit it via `POST /api/groups`): grant it `equipment.view` to let anonymous visitors reach the dashboard (login-to-elevate stays available); leave it empty for a login wall. Kiosk PIN elevation is configured here:

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/kiosk` | `system.admin` | Report `{enabled, target_group}`. The PIN and its hash are write-only and never returned. |
| PUT | `/api/kiosk` | `system.admin` | Set/replace the PIN from `{pin, target_group}` (argon2id off-thread). Bumps a kiosk `tokver` (invalidating prior kiosk sessions) and revokes their refresh tokens. `400` on a short PIN (min 4) or an unknown target group. `204` on success. |
| DELETE | `/api/kiosk` | `system.admin` | Disable kiosk PIN elevation, clear the PIN, and revoke all live kiosk sessions. `204`. |

Kiosk sessions are ordinary JWT sessions (`provider = KioskPin`) — revocable and listed in `/api/sessions` under the `kiosk` subject id — but carry no `prefs.self` (a shared terminal has no per-user preferences). The subject resolver validates them against the kiosk store's enabled flag + `tokver` rather than the user store, so disabling the kiosk (or replacing the PIN) drops outstanding kiosk sessions straight back to the Guest scope.

### Backup and restore

The web form of the [backup and restore options](configuration.md#backup-and-restore-options), which describe what a backup contains. In the web UI they are on the Backup tab of the Administration overlay.

| Method | Route | Requires | Description |
|---|---|---|---|
| GET | `/api/backup` | `system.admin` | `{secrets_allowed, restore_allowed, pending_restore, last_restore}`: the restore that waits for a restart and the result of the last one, or `null`. |
| POST | `/api/backup` | `system.admin` | Returns the backup file. Set `{passphrase}` (min 12 characters) to encrypt it and include secrets. |
| POST | `/api/backup/restore` | `system.admin` | Check a backup: `{backup, passphrase?, keep_schedules_enabled?, confirm?}`, where `backup` is the content of the file. Returns the sections that it would replace. With `confirm: true` the backup is kept and applied at the next start. `422` if the backup is not valid or the passphrase is wrong. |
| DELETE | `/api/backup/restore` | `system.admin` | Cancel the restore that waits for a restart. `204`. |

A restore is applied at the next start, before any service loads, because running services hold the current state in memory. The application cannot restart itself.

With `--auth-mode disabled`, anyone who can reach the API can use it. `POST /api/backup` then never returns secrets or authentication data and refuses a passphrase, and the restore routes answer `403`. Use the command line instead.

### Setup

The connection to the controller and the main services, saved in the [saved settings](configuration.md#saved-settings) for the next start. If the serial port cannot be opened at the start, the web server still runs, so that these routes can correct it.

| Method | Route | Requires | Description |
|---|---|---|---|
| GET | `/api/setup` | `system.admin` | `{needed, connected, connection_error, messages_received, change_blocked, restart_required, locked, settings}`. `needed` is true until the first message from a controller arrives. `locked` lists the groups that the command line decides. |
| PUT | `/api/setup` | `system.admin` | Save the groups in the body: `{connection?, emulation?, mqtt?, history?, schedules?}`. A new `connection` also needs `emulation`. The settings apply after a restart. `409` for a locked group; `422` if the application would not start with the settings. |
| GET | `/api/setup/serial-ports` | `system.admin` | `{ports: [{name, description}]}`: the serial ports of the computer. |
| POST | `/api/setup/test` | `system.admin` | Listen on a connection for up to 10 seconds: `{type: "local", serial_port}` or `{type: "network", remote_serial_port, transport}`. The answer is `{outcome, detail, bytes_received, messages_received}`. The test only listens; it never sends to the controller. |

With `--auth-mode disabled`, anyone who can reach the API can use the setup until the first message from a controller arrives. After that, `PUT /api/setup` and `POST /api/setup/test` answer `403`, so that nobody can redirect an installation that works.

### Administration

These routes exist only when `--auth-mode enabled`. Most require the `system.admin` entitlement; the self-service exceptions (own password, own sessions) are gated on `prefs.self` — i.e. simply being authenticated — with the admin-vs-self distinction enforced in-handler. A denied request answers `401` when anonymous and `403` when authenticated-but-unentitled.

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/users` | `system.admin` | List accounts (id, username, groups, `provider` (`Local`/`Proxy`/`Oidc`), `provider_groups` (groups given by the provider, already mapped), direct entitlements, disabled, tokver; never the password hash). |
| POST | `/api/users` | `system.admin` | Create an account from `{username, password, groups?, direct_entitlements?}`. `400` weak password / unknown entitlements; `409` duplicate username. |
| GET | `/api/users/{user_id}` | `system.admin` | Fetch one account record. `404` unknown. |
| PUT | `/api/users/{user_id}` | `system.admin` | Partial update of `username`/`groups`/`direct_entitlements`/`disabled`. A grant change bumps `tokver`; `disabled:true` also revokes every session. `409` on duplicate username or last-admin protection. |
| DELETE | `/api/users/{user_id}` | `system.admin` | Delete the account, revoke its sessions, forget its per-user prefs (audit retained). `409` for the last enabled admin. |
| PUT | `/api/users/{user_id}/password` | `prefs.self` | Set a password. An admin may set anyone's; any other subject only their own (`403` otherwise). On success bumps `tokver` and revokes every session. `400` if under 12 chars; `409` for an account that signs in through a provider. |
| GET | `/api/groups` | `system.admin` | List groups (name, entitlements, `built_in`). |
| POST | `/api/groups` | `system.admin` | Upsert a group by name from `{name, entitlements}`. A change bumps every member's `tokver`. `400` on unknown/malformed entitlements. |
| DELETE | `/api/groups/{group_name}` | `system.admin` | Delete a non-built-in group (members' `tokver` bumped). `404` unknown; `409` built-in. |
| GET | `/api/entitlements` | `system.admin` | List the known entitlement-action vocabulary (`{"actions":[...]}`) so the UI can enumerate what is assignable. |
| GET | `/api/signin-providers` | `system.admin` | How single sign-on is set up, read-only: for `proxy` and `oidc`, `enabled`, `options[]` (`{name, value}`; never the client secret) and `groups[]` (`{provider_group, app_group, exists}`; an empty `provider_group` means everyone). `oidc.last_failure` is `{reason, time_unix}`, or `null` once a sign-in succeeds. |
| GET | `/api/apikeys` | `system.admin` | List API-key metadata (id, label, entitlements, expiry, last-used, revoked); never the secret. |
| POST | `/api/apikeys` | `system.admin` | Create an entitlement-scoped key from `{label, entitlements, expiry_unix?}`. The `201` body carries the **shown-once** `secret` (`aak_...`) plus a `warning`. `400` missing label / bad entitlements. |
| DELETE | `/api/apikeys/{key_id}` | `system.admin` | Revoke a key (stays listed as revoked). `404` unknown. |
| GET | `/api/sessions` | `prefs.self` | List active refresh-token sessions. An admin sees every session; any other subject only their own. |
| DELETE | `/api/sessions/{session_id}` | `prefs.self` | Revoke one session ("log out that browser"). An admin may revoke any; any other subject only their own — a non-owned id answers `404` (indistinguishable from unknown, so ids are not enumerable). |

**Preferences are per-user.** When the identity system is on and the caller is authenticated, `GET`/`PUT /api/preferences` becomes subject-aware. The per-user fields — `temperature_units`, `theme`, `accent`, and `chemistry_bands` — are stored per account and synced server-side; a `GET` returns the live global defaults with the caller's overrides layered on top. Every other field is a **system/admin** preference (alert thresholds, history retention, energy tariff and rated watts, label overrides, spa-switch mapping, …) and a `PUT` touching one requires `system.admin` (`403` otherwise). An anonymous caller (or auth-mode disabled) reaches none of the per-user machinery — the whole document is global, and the SPA keeps an anonymous visitor's units/theme/accent choices in `localStorage`.

## Key request and response examples

### GET /api/equipment

Returns the full equipment state. The top-level keys are `temperatures`, `chemistry`, `configuration`, `devices`, `stats`, and `version`. The shape below shows the documented fields.

```json
{
  "temperatures": {
    "pool": { "celsius": 28, "fahrenheit": 82, "last_updated": 1782600000, "stale": false },
    "spa": null,
    "air": { "celsius": 24, "fahrenheit": 75, "last_updated": 1782600000, "stale": false },
    "pool_setpoint": { "celsius": 28, "fahrenheit": 82 },
    "spa_setpoint": { "celsius": 38, "fahrenheit": 100 },
    "staleness_threshold_seconds": 600
  },
  "chemistry": {
    "salt_ppm": 3200,
    "orp_mv": null,
    "ph": null,
    "chlorinator": {
      "generating_percent": 50,
      "generating_reason": "Generating",
      "duty_cycle": 50,
      "pool_setpoint_percent": 45,
      "spa_setpoint_percent": 50,
      "setpoint_percent": 45,
      "setpoints_cached": false,
      "status": "Generating",
      "health": "Ok",
      "health_flags": ["Ok"]
    }
  },
  "configuration": {
    "pool_configuration": "PoolOnly",
    "configuration_source": "DataHub",
    "expected_auxillary_count": 6,
    "expected_power_center_count": 1,
    "validation": {
      "passed": true,
      "expected_auxillaries": 6,
      "discovered_auxillaries": 6,
      "expected_power_centers": 1,
      "discovered_power_centers": 1,
      "anomalies": []
    },
    "bodies": [
      { "id": "Pool", "label": "Pool", "is_active": true,
        "temperature": { "celsius": 28, "fahrenheit": 82 },
        "setpoint": { "celsius": 28, "fahrenheit": 82 } }
    ]
  },
  "devices": { },
  "stats": { },
  "version": { }
}
```

Field notes (these are deliberate, not bugs):

- `salt_ppm` is a raw `uint16`. A value of `0` is emitted as-is, **not** nulled.
- `orp_mv` is `null` when the reported value is exactly `0` (no sensor on the wire).
- `ph` is `null` when the reported value is exactly `0.0`.
- `chlorinator` is `null` when no chlorinator (SWG) has been discovered; otherwise it carries `generating_percent`, `generating_reason`, `duty_cycle`, the configured setpoints, `status`, `health`, and `health_flags`.
- `generating_percent` is the **instantaneous** output and is `0` whenever the cell is idle — which alone cannot distinguish a chlorinator that is switched off from one that is configured and healthy but has no flow. `generating_reason` says which it is: `Generating`, `Off` (setpoint is 0%), `PumpOff` (configured, but no filter pump is running), `NoFlow` (a pump is running but the cell reports no flow), `Fault` (the cell is in a warning/error state), `Idle` (configured and not generating, no nameable reason), or `Unknown` (nothing reported yet). It is derived server-side so the web UI, MQTT and Home Assistant agree.
- The cell's wire status byte is a true bitfield, so more than one health condition can be active at once (e.g. a low-salt warning together with a high-current warning). `health` is the single worst-of-the-set flag (electrical/hardware flags outrank chemistry flags, which outrank routine-maintenance flags) — kept for backward compatibility with consumers that only expect one value. `health_flags` is the full array of every currently-active flag; it always contains at least `health` itself.
- `setpoint_percent` is the **configured target** for the currently active body (resolving to `pool_setpoint_percent` or `spa_setpoint_percent`, falling back to the last-known generating %); it is what the dashboard's Target slider seeds from.
- `setpoints_cached` is `true` while a reported `pool_setpoint_percent` / `spa_setpoint_percent` is still the value remembered from the last run — restored from the equipment cache (`--equipment-cache-file`, always on in the Home Assistant add-on) — and has not yet been confirmed by reading the panel's Set AquaPure page or by a command from this app. The panel may have been changed in the meantime (at the panel, in iAqualink), so clients should present such a target as "last known". It turns `false` per body as each is re-read or re-set, and is `false` on an installation without the cache.
- `validation` is an object once the startup scrape completes, or `null` before then. The spelling `expected_auxillary_count` (and the nested `expected_auxillaries` / `discovered_auxillaries`) is the exact field name in the payload.
- A temperature is either a `{ "celsius": ..., "fahrenheit": ... }` object or `null`.

### GET /api/equipment/buttons

```json
{
  "buttons": [
    {
      "id": "1f3c...uuid",
      "label": "Filter Pump",
      "display_label": "Filter Pump",
      "status": "On",
      "device_type": "FilterPump",
      "controllable": true
    }
  ]
}
```

A variable-speed pump also carries `rpm`, `power_watts`, `flow_gpm` and `readings_last_updated` (unix seconds), here, on the single-button route and under `devices.pumps` in `GET /api/equipment`. All four are `null` until the pump reports and again when it stops reporting; a stopped pump that still reports sends `0`. Only Pentair variable-speed pumps are read today, and the readings have not been checked against a real pump.

A heater that reports on the RS-485 bus (Jandy LX, LXi or heat pump) adds `heater_running` and `heater_faults` to its panel entry, in the same places. `heater_running` is what the heater says it is doing; `status` is the panel's view. `heater_faults` lists every active fault and is empty when there are none; both fields are `null` while a heater that reported before is silent, which is after 30 seconds without a status reply. A gas heater's report is shown on both `Pool Heat` and `Spa Heat`, because one heater serves either body; a heat pump's is shown on `Heat Pump`. The fault meanings come from the manufacturer's simulators and have not been checked against a real heater.

`controllable` is `false` for `Chlorinator` and `Unknown` device types (they are configurable/informational, not on/off toggles), and for a `Light` that is not linked to its relay.

A `Light` here is a separate RS-485 colour-light controller (bus ids `0xF0`–`0xF4`) that reports state and colour/mode, **not** the aux relay that switches it — that relay appears in this same list as a controllable `Auxillary`. Map the light to its relay with `--jandy-light-aux-map` (see [configuration.md](configuration.md)) and it becomes controllable: a toggle of the light is sent to the relay. Without the mapping no controller can act on the light, and `POST /api/equipment/buttons/{id}` returns `422`.

`status` is present whenever the device type has a status the panel reports, and omitted otherwise. `Auxillary`, `Cleaner`, `Light`, `Spillover` and `Sprinkler` all report the auxiliary vocabulary (`On`, `Off`, `Enabled`, `Pending`, `Unknown`); `Pump` reports `Off`/`Running`/`NotInstalled`/`Unknown`, `Heater` reports `Off`/`Heating`/`Enabled`/`NotInstalled`/`Unknown`, and `Chlorinator` reports `On`/`Off`/`Unknown`. Only `Unknown`-type devices carry no `status` member at all. A light whose watchdog has expired reports `Unknown` rather than staying stuck on its last known state.

### POST /api/equipment/buttons/{button_id} (toggle)

Toggle a single controllable device by its UUID.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/buttons/1f3c-...-uuid
```

```json
{ "id": "1f3c-...-uuid", "label": "Filter Pump", "status": "Off", "command": "toggled", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" }
```

Status mapping (from the command dispatcher result):

| Outcome | Status |
|---|---|
| Toggled successfully | `200` (body above) |
| No serial adapter / not ready / null dispatcher | `503` (with `Retry-After`) |
| A capable controller is still applying an earlier command (retry shortly) | `409` (with `Retry-After`) |
| Device id not found | `404` |
| Device type cannot be mapped to a command | `422` |
| Invalid value for the command | `400` |

`PoolConfiguration == Unknown` (system still starting) yields `503` for both GET and POST. A missing, unparseable, or unknown `button_id` yields `404`.

### What happened to an accepted command

A `200` from a command route means that a controller accepted the command, not that the panel acted on it. The app follows each accepted command to a final state. The response to an accepted command has a `command_id`. For a route that takes more than one field (`setpoints`, `chlorinator`, `iaq`), it is in the object of each accepted field. The controller schedule routes and `POST /api/schedules/{uuid}/promote` return it as well.

Use the id in one of these ways:

- Wait for the `CommandOutcome` event with that `command_id` on `/ws/equipment`. It is sent once, when the command reaches a final state, and can arrive before the HTTP response.
- Request `GET /api/equipment/commands/{command_id}`. The app remembers at least the last 64 commands, until it restarts.

```json
{
  "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11",
  "description": "toggle 'Pool Light'",
  "state": "Applied",
  "detail": "",
  "queued_at": 1798099200,
  "sent_at": 1798099201,
  "finished_at": 1798099203
}
```

The times are Unix epoch seconds; `sent_at` and `finished_at` are `null` until they are known. The `recent_commands` list of a controller (`GET /api/diagnostics/emulated-devices`) shows the same states:

| `state` | Meaning |
|---|---|
| `Queued` | Accepted. The result is not known yet. |
| `Applied` | The panel reported the requested state. |
| `Unconfirmed` | The command was sent, but the panel did not report the requested state within 60 seconds, or does not report it at all (a page button, for example). |
| `Failed` | The command was not sent. `detail` gives the reason. |

Only what the panel reports counts as `Applied`. A value that the app shows before the panel confirms it, such as a new chlorinator target, does not. The app never sends a command again by itself: a second toggle would undo the first.

### POST /api/equipment/setpoints

Set pool and/or spa water-temperature setpoints. Values are in **Celsius**. Each field is validated to be finite and within `-10.0 .. 50.0`; an out-of-range value returns `400` (`text/plain`). Either field may be omitted.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/setpoints \
  -H 'Content-Type: application/json' \
  -d '{ "pool": 28.0, "spa": 38.0 }'
```

```json
{
  "pool": { "status": "success", "celsius": 28.0, "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" },
  "spa":  { "status": "success", "celsius": 38.0, "command_id": "0b6f8f0a-52c3-4c7e-8b0d-2f4f0f7f9a3e" }
}
```

With no command dispatcher available the whole request returns `503` (`text/plain` "Command dispatcher not available"). If any accepted field's dispatch fails, the overall status follows the WORST per-field result -- `409` when a capable controller is still applying an earlier setpoint command (the body additionally carries a top-level `error`/`code: "setpoint_busy"`), `503` when no commandable controller exists, `500` otherwise -- while the per-field JSON still reports each field's individual `status`.

An emulated Serial Adapter queues commands for different targets, so `pool` and `spa` in one request are both sent. An emulated AqualinkTouch takes one command at a time. When it is the only controller available, a request with both fields applies `pool` and reports `409` for `spa`; send `spa` again after a short wait.

### POST /api/equipment/chlorinator

Set the chlorinator generating percentage and/or its boost mode.

The panel keeps an **independent output setpoint per body of water** — you can run the spa at 70% while the pool sits at 40% — so `body` selects which one `percentage` applies to. It is optional and defaults to `Pool`, which is what the single-value form has always driven, so existing callers are unaffected. Only `Pool` and `Spa` are accepted (case-insensitive); anything else is a `400`, because the panel has no row to write.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/chlorinator \
  -H 'Content-Type: application/json' \
  -d '{ "percentage": 60, "boost": false }'
```

- `percentage` is a number in `0 .. 100`.
- `body` is `Pool` (default) or `Spa`, and selects which setpoint `percentage` writes.
- `boost` is a boolean. The panel only offers a boost toggle, so nothing is pressed when boost is already in the state you ask for. If the state is not known, `false` needs an emulated OneTouch, which reads it from the panel.

```json
{
  "percentage": { "status": "success", "value": 60, "body": "Pool", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" },
  "boost":      { "status": "success", "value": false, "command_id": "0b6f8f0a-52c3-4c7e-8b0d-2f4f0f7f9a3e" }
}
```

**Note:** There are two distinct `503` shapes here. A missing dispatcher returns `text/plain` "Command dispatcher not available". A command that ran but failed returns the per-field JSON body with the mapped status code. A `409` means a capable controller exists but is still applying an earlier chlorinator command (e.g. an overlapping "Set" click landed mid-actuation) -- the body additionally carries a top-level `error`/`code: "chlorinator_busy"` and the client should retry shortly rather than treat it as a hard failure.

### POST /api/equipment/circulation

Set the circulation mode (which body of water the system circulates).

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/circulation \
  -H 'Content-Type: application/json' \
  -d '{ "mode": "spa" }'
```

`mode` is a string and must be one of `pool`, `spa`, or `spillover`. `pool` turns both spa mode and spillover off.

```json
{ "mode": "spa", "status": "success", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" }
```

POST-only: any non-`POST` method returns a bare `405`. A missing/non-string `mode`, or a value outside the allowed set, returns `400` (`text/plain`). With no command dispatcher available the request returns `503` (`text/plain` "Command dispatcher not available"). The HTTP status otherwise follows the command-dispatch result (`400` invalid value, `409` a capable controller is still applying an earlier command -- retry shortly, `503` no serial adapter / device not found, `422` unknown equipment type, `500` otherwise).

### POST /api/equipment/heater

Enable or disable a heater, identified by its body of water. `solar` is modelled as the shared heater.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/heater \
  -H 'Content-Type: application/json' \
  -d '{ "body": "spa", "enable": true }'
```

- `body` is a string and must be one of `pool`, `spa`, or `solar`.
- `enable` is a boolean.

```json
{ "body": "spa", "enable": true, "status": "success", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" }
```

POST-only: any non-`POST` method returns a bare `405`. A missing/non-string `body` (or a value outside the allowed set) or a missing/non-boolean `enable` returns `400` (`text/plain`). With no command dispatcher available the request returns `503` (`text/plain` "Command dispatcher not available"). The HTTP status otherwise follows the command-dispatch result (as for circulation, above), including `409` when a capable controller is still applying an earlier command.

### POST /api/equipment/iaq

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/iaq \
  -H 'Content-Type: application/json' \
  -d '{ "select_button": 3 }'
```

`select_button` is an integer in `0 .. 255`. Response: `200 {"select_button":{"status":"success","value":3,"command_id":"..."}}`. A missing dispatcher (or no commandable device) returns `503`; a capable controller still applying an earlier command returns `409` (retry shortly); a bad value returns `400`.

### POST /api/equipment/spaside-remotes

Two actions are supported. **`press`** actuates an emulated remote:

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/spaside-remotes \
  -H 'Content-Type: application/json' \
  -d '{ "action": "press", "address": 32, "button": 1 }'
```

| Outcome | Status |
|---|---|
| Press queued | `200` |
| No remote at that address | `404` |
| Remote is real (observe-only, not emulated) | `409` |
| Button out of range | `400` |

**`assign`** programs a switch button to a function:

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/spaside-remotes \
  -H 'Content-Type: application/json' \
  -d '{ "action": "assign", "switch": 1, "button": 2, "function": "Spa" }'
```

| Outcome | Status |
|---|---|
| Accepted | `200` |
| Invalid switch/button/function | `400` |
| Controller busy | `409` |
| No controller can program assignments | `503` |

**Note:** Two distinct `503` bodies exist. A null controller (dev/replay mode) returns `{"error":"Spa-side remote control is not available in this mode"}`. An `assign` with no capable controller returns `{"error":"No controller can program spa-switch assignments on this system"}`. A missing or unknown `action` returns `400`.

### GET /api/alerts

List the alerts that are raised now and the recorded ones, newest first. Alerts are recorded only with a history database (`--history-db`); without one, `history_enabled` is `false` and `events` is empty.

```bash
curl 'http://127.0.0.1:8080/api/alerts?limit=20'
```

```json
{ "active": [ { "condition": "salt_low", "ts": 1700086400, "detail": "Salt 2400 ppm below threshold 2700 ppm", "params": { "salt_ppm": 2400.0, "threshold_ppm": 2700.0 } } ],
  "history_enabled": true,
  "events": [
    { "condition": "salt_low", "state": "raised", "raised_ts": 1700086400, "cleared_ts": null, "detail": "Salt 2400 ppm below threshold 2700 ppm", "params": { "salt_ppm": 2400.0, "threshold_ppm": 2700.0 } },
    { "condition": "service_mode", "state": "cleared", "raised_ts": 1700000000, "cleared_ts": 1700000900, "detail": "Controller is in Service mode", "params": { "mode": "Service" } } ] }
```

One event covers the whole life of an alert. `state` is `raised`, `cleared`, or `unknown` when the app stopped while the alert was raised and did not raise it again after the restart. `limit` defaults to `50`, clamped to `1 .. 200`. To read older events, pass the last `raised_ts` as `before`.

### GET /api/history/series

List all series, or query one. Returns `503` when history is disabled (no history database configured).

```bash
# List every series and its metadata
curl http://127.0.0.1:8080/api/history/series
```

```json
[
  { "key": "temp/pool", "unit": "C", "label": "", "first_ts": 1700000000, "last_ts": 1700090000, "count": 900, "last_value": 28.1 },
  { "key": "device/4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b90", "unit": "state", "label": "Pool Light", "first_ts": 1700000000, "last_ts": 1700090000, "count": 18, "last_value": 0.0 }
]
```

`label` is the friendly display name. Device series are keyed by the stable
button UUID (`device/<uuid>`) so a device that is renamed after discovery (e.g.
`Aux5` → `Pool Light`) stays a single series. Variable-speed pumps add `pump/<uuid>/rpm`,
`pump/<uuid>/power` (W) and `pump/<uuid>/flow` (US gpm), which carry the pump's
label. The other analog series use an empty label.

```bash
# Query a single series within a time window
curl 'http://127.0.0.1:8080/api/history/series?key=temp/pool&from=1700000000&to=1700090000&max_points=500'
```

```json
{ "key": "temp/pool", "from": 1700000000, "to": 1700090000, "max_points": 500,
  "points": [ { "ts": 1700000000, "value": 28.1 } ],
  "summary": { "min": 26.4, "max": 29.0, "avg": 27.9 } }
```

For a reading, each point is the average of the samples in its part of the window, and `summary` gives the exact minimum, maximum and average of the window. `summary` is absent when the window has no samples.

For a device (`unit` is `state`), the points are the changes between on (`1`) and off (`0`). `initial` is the state at `from`, or `null` when nothing was recorded before it, and `on_seconds` is the exact time on in the window. When there are more than `max_points` changes, short pauses are joined into the runs around them; `on_seconds` does not change.

Windows longer than 30 days, and samples older than `--history-retention-days`, are read from hourly summaries. The resolution is then one hour at best, and `from` is rounded down to the hour for a reading.

Query parameters: `key` selects a series; an unknown key returns `404`. `from` defaults to `0`, `to` defaults to "now", and `to < from` returns `400`. `max_points` defaults to `500`, clamped to `1 .. 2000`.

### GET /api/history/export

Downloads the stored samples, without averaging, as CSV. Repeat `key` for more series; `from` and `to` work as above. **Export CSV** on the Trends page uses this route.

```bash
curl -o history.csv 'http://127.0.0.1:8080/api/history/export?key=temp/pool&key=chem/salt_ppm&from=1700000000'
```

```csv
time_utc,series,name,value,unit
2023-11-14 22:13:20,"temp/pool","",28.1,"C"
```

With `resolution=hour` the export contains the hourly summaries instead, which are kept for longer (`--history-summary-retention-days`). The Trends page uses it for ranges longer than 30 days.

```csv
time_utc,series,name,min,max,avg,count,on_seconds,unit
2023-11-14 22:00:00,"temp/pool","",27.9,28.4,28.1000,14,,"C"
2023-11-14 22:00:00,"device/4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b90","Pool Light",,,,1,1800,"state"
```

`count` is the number of samples, or of changes for a device. An hour without samples, or in which a device stayed off, has no row.

Times are UTC and temperatures are °C, whatever the display preferences. An export of more than 200,000 rows returns `413` with code `export_too_large`: use a shorter range or fewer series.

### GET /api/energy

Live figures, every known device, and one entry per local day. `from` and `to` are dates (`YYYY-MM-DD`) and default to the last 30 days. The rated watts and the tariff are set through the `energy` object of `PUT /api/preferences`. Field meanings are in the [OpenAPI document](#viewing-the-api-spec).

```bash
curl 'http://127.0.0.1:8080/api/energy?from=2026-12-01&to=2026-12-24'
curl -X PUT http://127.0.0.1:8080/api/preferences -H 'Content-Type: application/json' \
  -d '{"energy": {"currency": "AUD", "default_rate": 0.30, "rated_watts": {"Filter Pump": 1100}}}'
```

## WebSocket protocol

There are two WebSocket endpoints:

| Endpoint | Purpose |
|---|---|
| `/ws/equipment` | Live equipment, chemistry, temperature, status, and alert updates. |
| `/ws/equipment/stats` | Live statistics updates. |

Neither handler processes inbound client messages — the channels are server-to-client only.

### Frame envelope

Every frame is a JSON object with two fields:

```json
{ "type": "<EventType>", "payload": { } }
```

`type` is the name of a `WebSocket_EventTypes` value: `ChemistryUpdate`, `StatisticsUpdate`, `TemperatureUpdate`, `CirculationUpdate`, `PumpUpdate`, `HeaterUpdate`, `SystemStatusChange`, `SystemStateUpdate`, `ButtonStateChange`, `AlertTransition`, `CommandOutcome`, or `Unknown`.

### What each endpoint sends

`/ws/equipment` broadcasts:

- `ChemistryUpdate` — pH / ORP / salt, and the whole chlorinator object whenever its setpoints, output or health change
- `TemperatureUpdate`
- `CirculationUpdate` — circulation/heater mode changes
- `PumpUpdate` — a variable-speed pump's speed, power or flow changed, or the pump stopped reporting
- `HeaterUpdate` — a heater that reports on the bus started or stopped running, its faults changed, or it went silent
- `ButtonStateChange`
- `SystemStatusChange`
- `AlertTransition` — `{ "condition": ..., "state": "raised" | "cleared", "ts": ..., "detail": ..., "params": <object, optional> }` — `detail` is the English description; `params` carries the structured values behind it (e.g. `{"salt_ppm": 2400, "threshold_ppm": 2700}`) for translated UI text / automations (docs/i18n.md). Conditions: `chlorinator_fault`, `chlorinator_warning`, `salt_low`, `service_mode`, `serial_comms_loss`, `device_lost_comms` (a device that used to reply has been silent for more than five minutes; `params.devices` lists each one as `{ "kind", "id" }`, and the alert is sent as `raised` again when that list changes), and `temperature_stale` (pump running but the active body's water temperature has outlived `--temperature-staleness-threshold`; pump-off staleness is expected and never raises — the UI just ages the reading)
- `CommandOutcome` — an accepted command reached a final state

On connect, `/ws/equipment` enqueues exactly one `SystemStateUpdate` so a freshly connected client knows the current state immediately:

```json
{
  "type": "SystemStateUpdate",
  "payload": {
    "state": "ready",
    "pool_configuration": "PoolOnly",
    "equipment_mode": "Normal",
    "alerts": []
  }
}
```

`state` is one of `ready`, `starting`, or `service_mode`. `alerts` lists the alerts that are raised at that moment, each in the `AlertTransition` payload shape. Replace any alert state held from an earlier connection with this list.

`/ws/equipment/stats` sends `StatisticsUpdate` frames.

### Per-type payload fields

These are the fields the UI consumes from each frame's `payload`:

| Event type | Payload fields |
|---|---|
| `TemperatureUpdate` | `pool_temp`, `spa_temp`, `air_temp`, `pool_setpoint`, `spa_setpoint` — each a raw dual-unit object `{celsius, fahrenheit}` (same shape as REST `/api/equipment`; display formatting is the frontend's job, see `docs/i18n.md`) |
| `ChemistryUpdate` | `ph`, `orp`, `salt_level`; and `chlorinator` — the same object as `chemistry.chlorinator` in REST `/api/equipment` (`generating_percent`, `duty_cycle`, `status`, `health`, `health_flags`, `pool_setpoint_percent`, `spa_setpoint_percent`, `setpoint_percent`, `setpoints_cached`, `generating_reason`). It is present only on an event that reports a chlorinator change (the state is checked once a second and again immediately after a successful `POST /api/equipment/chlorinator`), and may be `null`, meaning the chlorinator is no longer present. A client must key on the field's *presence*, not its truthiness |
| `PumpUpdate` | `device_id`, `label`, `rpm`, `power_watts`, `flow_gpm`, `readings_last_updated` (unix seconds). Every reading is `null` once the pump stops reporting. It never confirms a command; `ButtonStateChange` does |
| `HeaterUpdate` | `device_id`, `label`, `heater_running`, `heater_faults` (array of fault names). Both are `null` once the heater goes silent |
| `ButtonStateChange` | `button_id`, `status`, `label` (optional) |
| `SystemStateUpdate` | `state`, `pool_configuration`, `equipment_mode` |
| `SystemStatusChange` | `status_type`, `source_name`, `source_type` |
| `CommandOutcome` | `command_id`, `description`, `state` (`Applied`, `Unconfirmed` or `Failed`), `detail`, `queued_at`, `sent_at`, `finished_at` — the same object as `GET /api/equipment/commands/{command_id}` |

### Connection limits

- Each connection has an outbound queue capped at **100** messages. When full, the oldest message is dropped (with a rate-limited warning) before the new one is enqueued.
- Inbound WebSocket frames are capped at **64 KiB**.
- The same HTTP limits apply to the upgrade request: the body limit, at most **1000** concurrent connections, and a **30-second** idle timeout.

### Keepalive and reverse proxies

Both endpoints send a WebSocket protocol-level ping after roughly **30 seconds** of silence (the server runs a 60-second idle timeout with keep-alive pings enabled — see `WebSocketServerTimeout()` in `src/core/http/server/websocket_timeouts.h`). This matters because `/ws/equipment` is change-driven: with the pool in a steady state no data frames flow for minutes, and without the pings a reverse proxy in front of the app would sever the quiet connection at its own idle timeout (nginx defaults `proxy_read_timeout` to 60 s; Cloudflare closes idle WebSockets after ~100 s), causing a spurious "Connection lost — retrying..." toast in the UI. Browsers answer pings automatically — clients do not need to implement anything.

If you run a reverse proxy in front of the application, any WebSocket/upstream idle timeout of **60 seconds or more** works out of the box. A proxy configured tighter than ~30 seconds will still drop quiet connections. A peer that stops answering pings is torn down by the server within the 60-second idle timeout.

## Prometheus metrics

`GET /metrics` returns Prometheus exposition text with content type `text/plain; version=0.0.4; charset=utf-8`. It is at the root, not under `/api`. A token-protected deployment requires the bearer token for `/metrics` too.

Series emitted:

| Metric | Type | Labels |
|---|---|---|
| `aqualink_build_info` | gauge (always `1`) | `version`, `commit` |
| `aqualink_serial_read_bytes_total` | counter | — |
| `aqualink_serial_write_bytes_total` | counter | — |
| `aqualink_messages_total` | counter | — |
| `aqualink_message_errors_total` | counter | `kind` (`checksum`, `deserialization`, `invalid_packet_format`, `generator`, `overlapping_packets`, `buffer_overflow`) |
| `aqualink_serial_errors_total` | counter | `kind` (`overflow`, `underflow`, `transmission_failure`) |
| `aqualink_latency_microseconds` | gauge | `stage` (`serial_read`, `serial_write`, `msg_proc`), `quantile` (`0.01`, `0.5`, `0.95`, `0.99`) |

A minimal scrape config:

```yaml
scrape_configs:
  - job_name: aqualink-automate
    static_configs:
      - targets: ['127.0.0.1:8080']
    # If a bearer token is configured:
    # authorization:
    #   credentials: '<token>'
```

## Viewing the API spec

The machine-readable OpenAPI spec is [swagger.yaml](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/assets/web/api/swagger.yaml). It is served as a **static asset**, not by a dedicated route handler, reachable at:

```http
GET /api/swagger.yaml
```

Because it is a static asset, it is served as raw YAML and (like all static assets) without authentication.

To browse it as interactive Swagger UI, use the Docker `docs` profile:

```bash
docker compose --profile docs up
# Swagger UI is then at http://localhost:8080
```

See [INSTALL.md](INSTALL.md) for the Swagger UI docs profile and other deployment details.

## Related documentation

- [Configuration reference](configuration.md) — `--api-auth-token`, `--address`, `--http-port`, and the TLS flags that control this server.
- [MQTT and Home Assistant](mqtt-home-assistant.md) — the MQTT control surface, an alternative to this HTTP API.
- [swagger.yaml](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/assets/web/api/swagger.yaml) — the machine-readable companion to this reference.
- [INSTALL.md](INSTALL.md) — installation and the Swagger UI docs profile.
