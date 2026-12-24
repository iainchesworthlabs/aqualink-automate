# Usage, HTTP API and WebSocket protocol

*For pool owners who use the web UI, and for developers who use the API. The specification for software is [swagger.yaml](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/assets/web/api/swagger.yaml). For the command-line options, see the [Configuration reference](configuration.md).*

This page tells you how to start the app and use the web UI. It also describes the HTTP REST API and the WebSocket protocol.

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

The app connects to the AquaLink panel over RS-485, through a local serial port or a network adapter. Use the procedure for your hardware.

**Connect to a local serial port.** Use this if the RS-485 adapter is connected to the machine that operates the app.

```bash
# Linux: an FTDI or CH340 USB adapter is usually /dev/ttyUSB0
aqualink-automate --serial-port /dev/ttyUSB0
```

```powershell
# Windows: the adapter is a COM port
aqualink-automate.exe --serial-port COM3
```

**Connect to a network adapter.** Use this if the panel is connected to a serial-to-ethernet adapter. The app uses RFC 2217 by default.

```bash
aqualink-automate --remote-serial-port 192.168.1.50:9001 --rfc2217
```

**Open the web UI.** By default, the web server binds to `127.0.0.1`, so you can open the UI only on the same machine. To open it from your LAN, set the address and the port:

```bash
aqualink-automate --serial-port /dev/ttyUSB0 --address 0.0.0.0 --http-port 8080
# Then open http://<host-ip>:8080/
```

**Security:** Authentication is off by default. With `0.0.0.0`, all persons on your network can control the pool. Before you use this address, enable authentication (see [Security model](#security-model)) and HTTPS.

## The web UI

The UI is a single-page application that uses Alpine.js. The server supplies the files from the document root (`--doc-root`), and the browser does all the other work.

When the page opens, it does these steps:

1. It loads Alpine.js and Chart.js from the server. It does not use an external CDN.
2. It sends `GET /api/auth/check`. If the result is `401`, it shows the login screen.
3. It gets the current state from the REST API. Then it opens the WebSocket connections.
4. If the WebSocket connection stops, it gets the data from the REST API every 30 seconds.

The page opens `/ws/equipment` and `/ws/equipment/stats`, with `ws://` for HTTP and `wss://` for HTTPS. After a disconnect, it connects again. The time between attempts increases from 1 second to 30 seconds. If there is a token, the page sends it in the WebSocket subprotocols `['aqualink', 'bearer.<token>']`.

The [README](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/README.md) shows the dashboard. The UI also has these views: Trends for the recorded history (`--history-db`), Schedules for the app scheduler (`--schedules-file`), and Settings.

![The Trends view — temperature, water-chemistry, and equipment-runtime history](assets/webui-trends.png)

![The Schedules view — app-managed schedules with a list/timeline toggle](assets/webui-schedules.png)

![The Settings view — appearance (theme, accent, language, units) and server-side system preferences](assets/webui-settings-language.png)

### Languages

The web UI has nine languages: English, German, Spanish, French, Arabic, Hebrew, Japanese, Simplified Chinese, and Yiddish. To select one, go to **Settings → Appearance → Language**. By default, the UI uses the language of the browser. The browser and the server store your selection, so it applies on all your devices.

For right-to-left languages (Arabic, Hebrew, Yiddish), the layout changes direction automatically. Numbers, dates, and temperatures use the format of the language. For example, Arabic uses Eastern Arabic-Indic digits. All temperatures use the unit (°C or °F) that you select.

![The dashboard in Arabic — the layout mirrors right-to-left and numbers render as Eastern Arabic-Indic digits](assets/webui-dashboard-arabic-rtl.png)

To add or correct a translation, see [Contributing translations](CONTRIBUTING.md#contributing-translations). For the technical details, see [docs/i18n.md](i18n.md).

### About, licence and third-party notices

The **About** page shows the version, the commit, the homepage, the licence (GNU General Public License v3.0), and the copyright. It also shows the firmware of the equipment and the available languages:

![The licence and copyright rows on the About page — the GNU General Public License v3.0 with a link to the source code, and the copyright line](assets/webui-about-licence-line.png)

The **Licences** section lists the items from other projects. These are the fonts (Bricolage Grotesque, Hanken Grotesk, Noto Sans Arabic, Noto Sans Hebrew), the scripts (Alpine.js, Chart.js, chartjs-adapter-date-fns with date-fns, QRCode.js), and the Feather icons. The fonts have the SIL Open Font License 1.1. The scripts and icons have the MIT licence. Each entry shows the version, the copyright, and the full licence text:

![The About page's Licences card — every bundled font, script and icon set with its copyright line and licence, and the SIL Open Font License text expanded](assets/webui-about-licences.png)

The list comes from `assets/web/scripts/config/third-party-notices.js`. If you add a library or a font, also add its entry to this file. If you do not, the test `e2e/about-licences.spec.ts` fails.

### Responsive layout

The UI is one web app for all devices. There is no separate mobile app. The layout and the navigation change with the width of the screen:

| Width | Band | Navigation |
|---|---|---|
| `< 640px` | Phone | A **bottom tab bar** (Dashboard · Trends · Schedules · More). **More** opens a menu with the other views, and the switches for dark mode and monitor-only mode. |
| `640–1023px` | Tablet | A **menu** button that opens the navigation at the side. |
| `≥ 1024px` | Desktop | All the links in the top bar. |

On a phone, the dashboard shows the most important items first:

- the pool, spa, and air temperatures at the top
- the equipment as tiles, two in each row. Touch a tile to toggle the device. The tile has the accent colour when the device is on.
- the heaters, with their setpoint buttons
- the water chemistry in one card, with the controls of the chlorinator.

A tablet in portrait position shows the cards in more than one column. A tablet in landscape position and a desktop show the full layout.

On small screens, the **Diagnostics** page shows only the most important data. To see the devices, the message statistics, the MQTT broker, the log levels, and the serial recording, select **Show advanced diagnostics**.

<p align="center">
  <img src="assets/aqualink-automate-mobile-dashboard.png" alt="The dashboard on a phone — condensed temperature header, equipment tap-tiles, and a bottom tab bar" width="300">
  &nbsp;&nbsp;
  <img src="assets/aqualink-automate-tablet-dashboard.png" alt="The dashboard on a tablet in portrait — multi-column card grid behind a hamburger menu" width="440">
</p>

The tests in `e2e/responsive.spec.ts` examine the layout on each type of screen.

## Security model

Authentication is **off by default**. All persons who can connect to the server can then use all the routes.

To require one shared token, set `--api-auth-token <token>`. These rules then apply:

- **All routes in `/api`, and `/metrics`,** require the header `Authorization: Bearer <token>`. If the token is missing or incorrect, the server returns `401 Unauthorized`. For an unknown `/api/*` path, the server also returns `401`, and not `404`. A client without a token thus cannot find the routes.
- **Static files do not require the token.** The browser must load them to show the login screen.
- **`GET /api/health` does not require the token.** Health checks of containers can thus use it. It returns only `{"status":"ok","uptime_seconds":N}`. `GET /api/health/detailed` requires the token, because it shows internal data.
- **WebSocket upgrades require the token.** A browser cannot set the `Authorization` header on a WebSocket upgrade. Send the token in the `Sec-WebSocket-Protocol` header (example: `Sec-WebSocket-Protocol: aqualink, bearer.<token>`). The server answers with the `aqualink` subprotocol.

There are two more checks, which are off by default (see the [Configuration reference](configuration.md)):

- **Origin.** Set one or more origins with `--api-allowed-origin`. The server then rejects a request or a WebSocket upgrade from all other origins with `403 Forbidden`.
- **CSRF header.** With `--api-require-csrf-header`, the methods that change state (`POST`, `PUT`, `DELETE`, …) must have an `X-Requested-With` header. If not, the server returns `403 Forbidden`. This does not apply to the WebSocket upgrade.

**Security:** With HTTP, the token goes through the network without encryption. If the server is available outside `localhost`, also use HTTPS.

### Identity system (`--auth-mode`)

The app also has an identity system with users, groups, and entitlements (see [SECURITY.md](SECURITY.md) and [auth-redesign.md](auth-redesign.md)). It replaces the shared token. To enable it, use `--auth-mode enabled`.

Each route then requires an **entitlement**, such as `equipment.view`, `equipment.control.*`, `schedules.view`, `schedules.edit`, `diagnostics.view`, `prefs.self`, or `system.admin`. An entitlement can also be for one device. For example, `equipment.control.aux:AUX3` permits only commands to AUX3.

If the client does not have the entitlement, the server returns `401` without a login, and `403` with a login. For an unknown `/api/*` path without a login, it returns `401`. Clients without a login have the entitlements of the Guest group, which has none by default.

See [Sessions](#sessions-slice-2), [Guest mode](#guest-mode), and [Administration](#administration) for the routes.

## HTTP API conventions

- **Paths.** The routes are in `/api`. There are two exceptions: `GET /metrics` is at the **root**, and the web UI is at `/`.
- **Cache.** Responses from the routes have `Cache-Control: no-store`. Browsers can cache the static files.
- **Request size.** The maximum size of a request body is **10000 bytes**.
- **Connections.** The server accepts a maximum of **1000** HTTP connections at the same time. The idle timeout is **30 seconds**.
- **Methods.** If a route does not support the method, the server returns `405 Method Not Allowed`. Some routes, such as the diagnostics routes, also return a JSON body, for example `{"error":"Method not allowed. Use GET."}`.
- **Content types.** JSON responses use `application/json`. Errors use `text/plain` or a JSON object `{"error":"..."}`, as shown for each route.

**Note:** In replay or developer mode, there is no serial adapter. The command routes (`POST`) then usually return `503` while `PoolConfiguration` is `Unknown`. This tells you that the system is not ready. It is not a fault.

## Route reference by tag

These routes are available when the web server is enabled.

### Health

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/health` | `200` `{"status":"ok","uptime_seconds":N}` | For the health checks of Docker and Kubernetes. It **never requires authentication** and has no sensitive data. The `HEALTHCHECK` of the Docker image uses it. |
| GET | `/api/health/detailed` | `200` JSON / `503` when not ready | Shows if the app is ready, with the uptime, the version, and a check of each subsystem. Returns `200` when the app knows the pool configuration, and `503` before that. **Can require authentication.** For the serial and protocol counters, see `/metrics`. |

### Version

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/version` | `200` JSON | App and build data, and the uptime. `git_info.uncommitted_changes` is `true` if a **tracked source file was different from the commit** at the time of the build. It is `false` for a release. |

### Equipment

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment` | `200` JSON | Full state block (temperatures, chemistry, configuration, devices, stats, version). |
| GET | `/api/equipment/devices` | `200` JSON | Devices grouped as `auxillaries`, `heaters`, `pumps`. |
| GET | `/api/equipment/version` | `200` JSON | `fields[]`, `model_number`, `fw_revision`. |
| POST | `/api/equipment/circulation` | `200` JSON | Set circulation mode (`pool`/`spa`/`spillover`). `400` (bad value), `409` (the previous command is still in progress, try again soon), `503` (no controller is available). For all other methods, the server returns `405`. |
| POST | `/api/equipment/heater` | `200` JSON | Enable/disable a heater by body of water (`pool`/`spa`/`solar`). `400` (bad value), `409` (controller busy, try again soon), `503` (no controller is available). For all other methods, the server returns `405`. |

### Buttons

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment/buttons` | `200` JSON | List of buttons with `controllable` flag. |
| POST | `/api/equipment/buttons` | `200` empty `text/html` | Placeholder (no-op). |
| GET | `/api/equipment/buttons/{button_id}` | `200` JSON | `503` (system not ready), `404` (bad/unknown id). |
| POST | `/api/equipment/buttons/{button_id}` | `200` JSON (toggled) | `503`, `409` (controller busy, try again soon), `404`, `422`, `400` (see below). |
| GET | `/api/equipment/aux-slots` | `200` JSON | `slots[]` has one row for each aux id (a maximum of 32, or the maximum of the detected model). Each row has the device state, and the presence and label overrides. The "Device Names" section in Settings uses this route. |
| PUT | `/api/equipment/aux-slots/{aux_id}` | `200` JSON (updated slot) | Set the presence override of an aux (`"auto"`\|`"present"`\|`"absent"`). This changes the *detection* of the device. It does not switch the relay. `400` (bad body/value), `404` (unknown aux id), `503` (preferences unavailable). Requires `system.admin`. The change applies immediately to REST, WebSocket, MQTT, and Home Assistant. |

### Devices

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/equipment/iaq` | — | POST only (see Setpoints/commands). |
| POST | `/api/equipment/iaq` | `200` JSON | `select_button` (0..255). `503` no dispatcher / no commandable device, `409` controller busy (try again soon), `400` bad value. |
| GET | `/api/equipment/spaside-remotes` | `200` JSON | `remotes`, `assignments`, `requested`. |
| POST | `/api/equipment/spaside-remotes` | `200` JSON | `press` / `assign` actions (see below). |

### Setpoints

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment/setpoints` | `200` JSON | `pool_setpoint`, `spa_setpoint`. |
| POST | `/api/equipment/setpoints` | `200` JSON | `400` (bad value), `409` (the previous command is still in progress, try again soon), `503` (no controller is available), `500` (dispatch failed for any other reason). |
| POST | `/api/equipment/chlorinator` | `200` JSON | `400` (bad body), `409` (the previous chlorinator command is still in progress, try again soon), `503` (no chlorinator is available). |

### Diagnostics

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/diagnostics/emulated-devices` | `200` JSON | Per-device diagnostics array (emulated). |
| GET | `/api/diagnostics/actual-devices` | `200` JSON | Per-device diagnostics array (bus-discovered). |
| GET / POST | `/api/diagnostics/logging` | `200` JSON | GET returns channels + levels; POST sets a level. |
| GET | `/api/diagnostics/options` | `200` JSON | `options[]` of `{name, short_name, description}`. |
| GET | `/api/diagnostics/mqtt` | `200` JSON | `enabled` + MQTT connection diagnostics. |
| GET | `/api/diagnostics/matter` | `200` JSON | `enabled` + Matter sidecar status (cached). |
| GET / POST | `/api/diagnostics/aux-rediscovery` | `200` JSON | GET returns `{in_progress, last_cleared_count}`; POST clears all automatically detected auxiliaries and starts discovery again. It does not change slots that you forced present. `409` discovery is already in progress, or the controller is not active; `503` no OneTouch controller. POST requires `system.admin`. |
| GET / POST | `/api/diagnostics/recording` | `200` JSON | GET returns `{recording, file, bytes}`; POST starts/stops. `400` bad body / rejected filename; `409` already/not recording; `503` no recorder (dev-mode/replay). |
| GET | `/api/diagnostics/recording/captures` | `200` JSON | `captures[]` of `{name, bytes, modified}` — the finished captures on the server, newest first. |
| GET | `/api/diagnostics/recording/captures/{filename}` | `200` file | Downloads one capture (`Content-Disposition: attachment`). `400` rejected filename; `404` unknown capture; `413` larger than the 64 MiB download limit. |
| GET / POST | `/api/diagnostics/profiling` | `200` JSON | GET reports `{enabled, running, backend, available}`; POST controls it (`start`/`stop`/`select`). `400` (bad body), `409` (no backend in this build), `503` (no controller). |

The read-only diagnostics routes accept only `GET`. For other methods, the server returns `405` with a JSON body.

**Captures.** The server writes a recording to the capture directory (`--capture-directory`, default `<cwd>/captures`). The `filename` must be a `*.cap` name without a path. The download route uses the same rule, so these routes cannot read or write other files. The responses do not show the directory. The list includes only the files that you can download. `modified` is the number of seconds since the Unix epoch. `GET` requires `diagnostics.view`, and the recording `POST` requires `system.admin`. See [Serial record / replay](RECORD_REPLAY.md).

### History

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/history/series` | `200` JSON | `503` when history is disabled; `404` unknown key; `400` if `to` < `from`. |

### Schedules

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/schedules` | `200` array | `503` when scheduler disabled. |
| POST | `/api/schedules` | `201` JSON | `400` invalid body; `503` disabled. |
| GET | `/api/schedules/{uuid}` | `200` JSON | `404` unknown; `503`; `400` missing uuid. |
| PUT | `/api/schedules/{uuid}` | `200` JSON | `400`, `404`, `503`. |
| DELETE | `/api/schedules/{uuid}` | `204` | `404`, `503`. |
| POST | `/api/schedules/{uuid}/promote` | `200` `{status:"queued", schedule}` | `404` unknown; `409` the controller is busy with an earlier program change (try again soon); `422` no on/off complement or non-button action; `400` not representable (`blockers[]`); `503`. |
| GET | `/api/controller/schedules` | `200` `{status, active_group, schedules[]}` | `503` when the store is unavailable. |
| POST | `/api/controller/schedules` | `200` `{status:"queued", schedule}` | `400` bad body / not representable (with `blockers[]`); `409` controller busy (try again soon); `503` no writer. |
| PUT | `/api/controller/schedules/{id}` | `200` `{status:"queued", schedule}` | `404` unknown id; `400` bad body / not representable (with `blockers[]`); `409` controller busy (try again soon); `503` no writer. |
| DELETE | `/api/controller/schedules/{id}` | `200` `{status:"queued"}` | `404` unknown id; `409` controller busy (try again soon); `503` no writer. |

There are two types of schedule:

- **App schedules** (`/api/schedules`) are actions that the app does at a specified time.
- **Controller schedules** (`/api/controller/schedules`) are the built-in programs of the
  controller, with a start time and a stop time.

For controller schedules, `status` is `available`, `pending_capture` (the app cannot read
them yet), or `unsupported`. The controller has two program groups (A and B), and only one
is active. `active_group` is the name of the active group. The app can read only the
schedules of that group.

When you write a controller schedule, the app uses the Program menu of the panel. This
takes time. A `200` tells you only that the change is in the queue, so use `GET` to see the
result. If the controller cannot store the schedule, the server returns `400` with a list
of `blockers`. The web UI shows the two types in one timeline. For the design, see
[schedules-design.md](schedules-design.md). For the protocol, see
[iaq_schedule_protocol.md](iaq_schedule_protocol.md).

### Preferences

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/preferences` | `200` JSON | `503` when the service is unavailable. |
| PUT | `/api/preferences` | `200` JSON | `400` (invalid JSON or apply failure), `503`. The server merges the `ui` object at its top level. To delete a `ui.*` key, set it to null. `aux_presence_overrides` (aux id to `"present"`\|`"absent"`) applies immediately. To change only one slot, use `PUT /api/equipment/aux-slots/{aux_id}`. |

### Metrics

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/metrics` | `200` `text/plain` | Prometheus format. This route is at the **root**, and not in `/api`. |

### Authentication

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/auth/check` | `200` `{"authenticated":true}` | Returns `401` if authentication is necessary and the client is not authorized. |
| GET | `/api/auth/me` | `200` JSON | The user of the request: `posture` (`"disabled"`/`"enabled"`), `id`, `username` (the username of the account or the label of the API key. If it is empty, use `id`), `authenticated`, `provider`, `groups[]`, `entitlements[]`. The web UI uses this to select which controls to show. The route requires **no entitlement**. With `--auth-mode disabled`, `entitlements` is empty, because all requests are permitted. |

#### Sessions (Slice 2)

These routes are available only with `--auth-mode enabled`. They require **no entitlement**, because a client uses them to sign in or sign out. The server examines the credentials in the request body.

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| POST | `/api/auth/login` | open | Sign in with `{username, password}`. The response is `{access_token, refresh_token, session_id, token_type:"Bearer"}`. `401` on bad credentials; `429` (`Retry-After: 900`) when the account is locked after too many failures. |
| POST | `/api/auth/refresh` | open | Send `{refresh_token}` to get a new `{access_token, refresh_token}` pair. You can use each refresh token one time only. `401` if the token is invalid or expired. If a client uses a token again, the server also stops the session. |
| POST | `/api/auth/logout` | open (`everywhere` needs auth) | Stop the session of `{refresh_token}`. Always returns `204`. With `{"everywhere":true}`, it stops **all** the sessions of the user. This requires a login (`401` without it). |
| POST | `/api/auth/setup` | open | Create the first administrator from `{username, password}`. This operates only if there are no users. `201` on success; `403` if a user already exists; `400` if the password has fewer than 12 characters or a field is missing. |
| POST | `/api/auth/pin` | open | **Kiosk PIN login:** send `{pin}` to get a `{access_token, refresh_token, session_id, token_type:"Bearer"}` session in the group that the administrator selected. `401` if the PIN is incorrect or disabled; `429` (`Retry-After: 900`) after too many failures. |

### Guest mode

`/api/auth/me` also returns `kiosk_enabled`, so that the login screen can show the PIN field. The entitlements of the **Guest** group control what visitors can do without a login. To change them, use `POST /api/groups`. For example, with `equipment.view`, visitors can see the dashboard. These routes control the kiosk PIN:

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/kiosk` | `system.admin` | Returns `{enabled, target_group}`. It does not return the PIN. |
| PUT | `/api/kiosk` | `system.admin` | Set the PIN from `{pin, target_group}`. This stops the existing kiosk sessions. `400` if the PIN has fewer than 4 characters or the group is unknown. `204` on success. |
| DELETE | `/api/kiosk` | `system.admin` | Disable the kiosk PIN, delete it, and stop all kiosk sessions. `204`. |

Kiosk sessions show in `/api/sessions` with the subject id `kiosk`, and an administrator can stop them. They do not have `prefs.self`, because a shared device has no preferences of its own.

### Administration

These routes are available only with `--auth-mode enabled`. Most of them require `system.admin`. Users with `prefs.self` can change their own password and sessions. The server returns `401` without a login, and `403` without the entitlement.

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/users` | `system.admin` | List the accounts (id, username, groups, direct entitlements, disabled, tokver). |
| POST | `/api/users` | `system.admin` | Create an account from `{username, password, groups?, direct_entitlements?}`. `400` short password or unknown entitlements; `409` the username already exists. |
| GET | `/api/users/{user_id}` | `system.admin` | Get one account. `404` unknown. |
| PUT | `/api/users/{user_id}` | `system.admin` | Change `username`, `groups`, `direct_entitlements`, or `disabled`. `disabled:true` also stops all the sessions of the user. `409` if the username already exists, or if this is the last administrator. |
| DELETE | `/api/users/{user_id}` | `system.admin` | Delete the account, its sessions, and its preferences. The audit trail stays. `409` for the last enabled administrator. |
| PUT | `/api/users/{user_id}/password` | `prefs.self` | Set a password. An administrator can set all passwords, and other users only their own (`403`). This stops all the sessions of the user. `400` if the password has fewer than 12 characters. |
| GET | `/api/groups` | `system.admin` | List groups (name, entitlements, `built_in`). |
| POST | `/api/groups` | `system.admin` | Create or change a group from `{name, entitlements}`. `400` if an entitlement is unknown. |
| DELETE | `/api/groups/{group_name}` | `system.admin` | Delete a group. `404` unknown; `409` for a built-in group. |
| GET | `/api/entitlements` | `system.admin` | List all the entitlements that you can assign (`{"actions":[...]}`). |
| GET | `/api/apikeys` | `system.admin` | List the API keys (id, label, entitlements, expiry, last used, revoked), without the secrets. |
| POST | `/api/apikeys` | `system.admin` | Create a key from `{label, entitlements, expiry_unix?}`. The `201` response has the `secret` (`aak_...`) and a `warning`. The server **shows the secret only one time**. `400` missing label or incorrect entitlements. |
| DELETE | `/api/apikeys/{key_id}` | `system.admin` | Revoke a key. It stays in the list with the revoked mark. `404` unknown. |
| GET | `/api/sessions` | `prefs.self` | List the active sessions. An administrator sees all sessions, and other users only their own. |
| DELETE | `/api/sessions/{session_id}` | `prefs.self` | Stop one session. An administrator can stop all sessions, and other users only their own. For the session of a different user, the server returns `404`. |

**Preferences for each user.** With a login, `GET` and `PUT /api/preferences` use the preferences of the user for `temperature_units`, `theme`, `accent`, and `chemistry_bands`. `GET` returns the global values with the changes of the user. All other fields are for the full system, and `PUT` requires `system.admin` for them (`403` without it). Without a login, there are only global preferences. The browser then keeps the units, theme, and accent.

## Key request and response examples

### GET /api/equipment

Returns the full state of the equipment:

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

Notes about the fields:

- `salt_ppm` can be `0`. The server does **not** change it to null.
- `orp_mv` and `ph` are `null` when the panel reports `0`, because there is no sensor.
- `chlorinator` is `null` if the app did not discover a chlorinator (SWG).
- `generating_percent` is the output **at this moment**. It is `0` when the cell does not operate.
- `generating_reason` is the reason for the output: `Generating`, `Off` (the setpoint is 0%), `PumpOff` (no filter pump operates), `NoFlow` (a pump operates, but there is no water flow), `Fault` (a warning or an error), `Idle` (the reason is not known), or `Unknown` (there is no data yet).
- `health` is the most important health condition of the cell. More than one condition can be active at the same time, and `health_flags` lists all of them. Hardware conditions are more important than chemistry conditions, and chemistry conditions are more important than maintenance conditions.
- `setpoint_percent` is the **configured target** for the active body. If there is no target, it is the last known output.
- `setpoints_cached` is `true` when the setpoints come from the equipment cache (`--equipment-cache-file`) and the panel did not confirm them yet. A person can change them at the panel or in iAqualink while the app is off, so show such a value as "last known".
- `validation` is `null` until the app reads the full configuration at startup. The spelling of `expected_auxillary_count`, `expected_auxillaries`, and `discovered_auxillaries` is the correct field name.
- A temperature is a `{ "celsius": ..., "fahrenheit": ... }` object, or `null`.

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

`controllable` is `false` for the types `Chlorinator`, `Light`, and `Unknown`.

A `Light` is an RS-485 colour-light controller (bus ids `0xF0`–`0xF4`), and **not** the aux relay that switches the light. It is read-only, and gives you the state and the colour mode. To switch the light, use its relay, which is an `Auxillary` in the same list. A `POST` to a light returns `422`.

The `status` values are different for each type:

| Type | Values |
|---|---|
| `Auxillary`, `Cleaner`, `Light`, `Spillover`, `Sprinkler` | `On`, `Off`, `Enabled`, `Pending`, `Unknown` |
| `Pump` | `Off`, `Running`, `NotInstalled`, `Unknown` |
| `Heater` | `Off`, `Heating`, `Enabled`, `NotInstalled`, `Unknown` |
| `Chlorinator` | `On`, `Off`, `Unknown` |

A device of the type `Unknown` has no `status`. If a light does not send data for some time, its status becomes `Unknown`.

### POST /api/equipment/buttons/{button_id} (toggle)

Toggle one device by its UUID.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/buttons/1f3c-...-uuid
```

```json
{ "id": "1f3c-...-uuid", "label": "Filter Pump", "status": "Off", "command": "toggled" }
```

The server returns these codes:

| Outcome | Status |
|---|---|
| The command was successful | `200` (body above) |
| No serial adapter, or the system is not ready | `503` (with `Retry-After`) |
| The previous command is still in progress (try again soon) | `409` (with `Retry-After`) |
| Unknown device id | `404` |
| The app cannot send a command to this type of device | `422` |
| Invalid value for the command | `400` |

While the system starts (`PoolConfiguration` is `Unknown`), GET and POST return `503`. If `button_id` is missing or incorrect, they return `404`.

### POST /api/equipment/setpoints

Set the temperature setpoints of the pool, the spa, or the two together. The values are in **Celsius**, from `-10.0` to `50.0`. If a value is out of range, the server returns `400` (`text/plain`).

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/setpoints \
  -H 'Content-Type: application/json' \
  -d '{ "pool": 28.0, "spa": 38.0 }'
```

```json
{
  "pool": { "status": "success", "celsius": 28.0 },
  "spa":  { "status": "success", "celsius": 38.0 }
}
```

If no command dispatcher is available, the server returns `503` (`text/plain` "Command dispatcher not available"). If one of the commands fails, the JSON body has the `status` of each field, and the HTTP code is for the most important failure:

- `409` if the previous setpoint command is still in progress. The body also has `error` and `code: "setpoint_busy"`.
- `503` if no controller is available.
- `500` for all other failures.

### POST /api/equipment/chlorinator

Set the output percentage of the chlorinator, the boost mode, or the two together.

The panel has a **separate setpoint for the pool and for the spa**. Use `body` to select one.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/chlorinator \
  -H 'Content-Type: application/json' \
  -d '{ "percentage": 60, "boost": false }'
```

- `percentage` is a number from `0` to `100`.
- `body` is `Pool` (default) or `Spa`. For other values, the server returns `400`.
- `boost` is a boolean.

```json
{
  "percentage": { "status": "success", "value": 60 },
  "boost":      { "status": "success", "value": false }
}
```

**Note:** There are two types of `503` response. If no dispatcher is available, the body is `text/plain` ("Command dispatcher not available"). If a command fails, the body is JSON with the status of each field.

A `409` tells you that the previous chlorinator command is still in progress. The body also has `error` and `code: "chlorinator_busy"`. Try again soon.

### POST /api/equipment/circulation

Set the circulation mode, which selects the body of water that the pump circulates.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/circulation \
  -H 'Content-Type: application/json' \
  -d '{ "mode": "spa" }'
```

`mode` is `pool`, `spa`, or `spillover`.

```json
{ "mode": "spa", "status": "success" }
```

The server returns these codes for failures:

| Code | Cause |
|---|---|
| `400` | `mode` is missing or incorrect. |
| `405` | The method is not `POST`. |
| `409` | The previous command is still in progress. Try again soon. |
| `422` | The type of equipment is unknown. |
| `503` | No command dispatcher, serial adapter, or device is available. |
| `500` | Other failures. |

### POST /api/equipment/heater

Enable or disable a heater. `body` selects the heater, and `solar` is the shared heater.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/heater \
  -H 'Content-Type: application/json' \
  -d '{ "body": "spa", "enable": true }'
```

- `body` is `pool`, `spa`, or `solar`.
- `enable` is a boolean.

```json
{ "body": "spa", "enable": true, "status": "success" }
```

The codes for failures are the same as for `POST /api/equipment/circulation`. If `body` or `enable` is missing or incorrect, the server returns `400`.

### POST /api/equipment/iaq

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/iaq \
  -H 'Content-Type: application/json' \
  -d '{ "select_button": 3 }'
```

`select_button` is an integer from `0` to `255`. The response is `200 {"select_button":{"status":"success","value":3}}`. The server returns `400` for an incorrect value, `409` if the previous command is still in progress, and `503` if no device is available.

### POST /api/equipment/spaside-remotes

There are two actions. **`press`** presses a button on an emulated remote:

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/spaside-remotes \
  -H 'Content-Type: application/json' \
  -d '{ "action": "press", "address": 32, "button": 1 }'
```

| Outcome | Status |
|---|---|
| The command is in the queue | `200` |
| No remote at that address | `404` |
| The remote is real, and the app can only observe it | `409` |
| Button out of range | `400` |

**`assign`** gives a function to a switch button:

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/spaside-remotes \
  -H 'Content-Type: application/json' \
  -d '{ "action": "assign", "switch": 1, "button": 2, "function": "Spa" }'
```

| Outcome | Status |
|---|---|
| Accepted | `200` |
| Incorrect switch, button, or function | `400` |
| Controller busy | `409` |
| No controller can store the assignment | `503` |

**Note:** There are two `503` responses. In developer or replay mode, the body is `{"error":"Spa-side remote control is not available in this mode"}`. If no controller can store an `assign`, the body is `{"error":"No controller can program spa-switch assignments on this system"}`. If `action` is missing or unknown, the server returns `400`.

### GET /api/history/series

List all the series, or get the data of one. If the history is off (no `--history-db`), the server returns `503`.

```bash
# List all the series
curl http://127.0.0.1:8080/api/history/series
```

```json
[
  { "key": "temp/pool", "unit": "C", "label": "", "first_ts": 1700000000, "last_ts": 1700090000, "count": 900 },
  { "key": "device/4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b90", "unit": "state", "label": "Pool Light", "first_ts": 1700000000, "last_ts": 1700090000, "count": 18 }
]
```

`label` is the name that the UI shows. The key of a device series is the UUID of its button
(`device/<uuid>`). If you change the name of a device, the series thus stays the same.
Analog series have an empty label.

```bash
# Get one series for a period of time
curl 'http://127.0.0.1:8080/api/history/series?key=pool_temp&from=1700000000&to=1700090000&max_points=500'
```

```json
{ "key": "pool_temp", "from": 1700000000, "to": 1700090000, "max_points": 500,
  "points": [ { "ts": 1700000000, "value": 28.1 } ] }
```

The query parameters are:

- `key` — the series. If it is unknown, the server returns `404`.
- `from` — the start time. The default is `0`.
- `to` — the end time. The default is the current time. If it is before `from`, the server returns `400`.
- `max_points` — the maximum number of points, from `1` to `2000`. The default is `500`.

## WebSocket protocol

There are two WebSocket endpoints:

| Endpoint | Purpose |
|---|---|
| `/ws/equipment` | Changes to the equipment, chemistry, temperature, status, and alerts. |
| `/ws/equipment/stats` | Changes to the statistics. |

The server ignores messages from the client.

### Frame envelope

Each frame is a JSON object with two fields:

```json
{ "type": "<EventType>", "payload": { } }
```

`type` is one of these values: `ChemistryUpdate`, `StatisticsUpdate`, `TemperatureUpdate`, `CirculationUpdate`, `SystemStatusChange`, `SystemStateUpdate`, `ButtonStateChange`, `AlertTransition`, or `Unknown`.

### What each endpoint sends

`/ws/equipment` sends:

- `ChemistryUpdate` — pH, ORP, and salt, and the full chlorinator object when its setpoints, output, or health change
- `TemperatureUpdate`
- `CirculationUpdate` — circulation/heater mode changes
- `ButtonStateChange`
- `SystemStatusChange`
- `AlertTransition` — `{ "condition": ..., "state": "raised" | "cleared", "ts": ..., "detail": ..., "params": <object, optional> }` — `detail` is the English description. `params` has the values (example: `{"salt_ppm": 2400, "threshold_ppm": 2700}`) for translations and automations. The conditions are `chlorinator_fault`, `chlorinator_warning`, `salt_low`, `service_mode`, `serial_comms_loss`, and `temperature_stale` (the pump operates, but the water temperature of the active body is older than `--temperature-staleness-threshold`)

When a client connects, `/ws/equipment` sends one `SystemStateUpdate` with the current state:

```json
{
  "type": "SystemStateUpdate",
  "payload": {
    "state": "ready",
    "pool_configuration": "PoolOnly",
    "equipment_mode": "Normal"
  }
}
```

`state` is `ready`, `starting`, or `service_mode`.

`/ws/equipment/stats` sends `StatisticsUpdate` frames.

### Per-type payload fields

These are the fields that the UI uses from each `payload`:

| Event type | Payload fields |
|---|---|
| `TemperatureUpdate` | `pool_temp`, `spa_temp`, `air_temp`, `pool_setpoint`, `spa_setpoint` — each one is an object `{celsius, fahrenheit}`, the same as in `/api/equipment` |
| `ChemistryUpdate` | `ph`, `orp`, `salt_level`; and `chlorinator` — the same object as `chemistry.chlorinator` in REST `/api/equipment` (`generating_percent`, `duty_cycle`, `status`, `health`, `health_flags`, `pool_setpoint_percent`, `spa_setpoint_percent`, `setpoint_percent`, `setpoints_cached`, `generating_reason`). The field is there only when the chlorinator changed. If it is `null`, the chlorinator is no longer available. A client must thus examine if the field *is there*, and not only its value |
| `ButtonStateChange` | `button_id`, `status`, `label` (optional) |
| `SystemStateUpdate` | `state`, `pool_configuration`, `equipment_mode` |
| `SystemStatusChange` | `status_type`, `source_name`, `source_type` |

### Connection limits

- The queue of each connection can hold **100** messages. When it is full, the server removes the oldest message.
- The maximum size of a WebSocket frame from the client is **64 KiB**.
- The HTTP limits also apply to the upgrade request (see [HTTP API conventions](#http-api-conventions)).

### Keepalive and reverse proxies

The server sends a WebSocket ping after approximately **30 seconds** without data. Browsers answer the ping automatically. If a client does not answer, the server closes the connection after 60 seconds.

The ping keeps the connection open when the pool does not change. Without it, a reverse proxy closes a connection that has no data. For example, nginx closes it after 60 seconds.

If you use a reverse proxy, set its idle timeout to **60 seconds or more**. With less than approximately 30 seconds, the proxy closes the connection.

## Prometheus metrics

`GET /metrics` returns text in the Prometheus format (`text/plain; version=0.0.4; charset=utf-8`). If you use authentication, `/metrics` also requires it.

The metrics are:

| Metric | Type | Labels |
|---|---|---|
| `aqualink_build_info` | gauge (always `1`) | `version`, `commit` |
| `aqualink_serial_read_bytes_total` | counter | — |
| `aqualink_serial_write_bytes_total` | counter | — |
| `aqualink_messages_total` | counter | — |
| `aqualink_message_errors_total` | counter | `kind` (`checksum`, `deserialization`, `invalid_packet_format`, `generator`, `overlapping_packets`, `buffer_overflow`) |
| `aqualink_serial_errors_total` | counter | `kind` (`overflow`, `underflow`, `transmission_failure`) |
| `aqualink_latency_microseconds` | gauge | `stage` (`serial_read`, `serial_write`, `msg_proc`), `quantile` (`0.01`, `0.5`, `0.95`, `0.99`) |

An example of a Prometheus configuration:

```yaml
scrape_configs:
  - job_name: aqualink-automate
    static_configs:
      - targets: ['127.0.0.1:8080']
    # If you use a bearer token:
    # authorization:
    #   credentials: '<token>'
```

## Viewing the API spec

The OpenAPI specification is [swagger.yaml](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/assets/web/api/swagger.yaml). The app supplies it at this path, without authentication:

```http
GET /api/swagger.yaml
```

To see it in Swagger UI, use the Docker `docs` profile:

```bash
docker compose --profile docs up
# Swagger UI is then at http://localhost:8080
```

For more data, see [INSTALL.md](INSTALL.md).

## Related documentation

- [Configuration reference](configuration.md) — all the options of the server.
- [MQTT and Home Assistant](mqtt-home-assistant.md) — control through MQTT, as an alternative to the HTTP API.
- [swagger.yaml](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/assets/web/api/swagger.yaml) — the OpenAPI specification.
- [INSTALL.md](INSTALL.md) — installation and Docker.
