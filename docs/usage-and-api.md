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

To see the web UI before you install the app, open the [demo in your browser](https://iainchesworthlabs.com/aqualink-automate/demo/). It has a simulated pool.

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

**Set up the app in the web UI.** You can also start the app without a serial option, and open the web UI. If there is no connection to a controller, the setup opens automatically. It shows a list of the serial ports. It also listens on a port to find if the controller is there. The setup saves the connection, control, MQTT, history, and schedules. The app sends messages to the controller only if you select **Monitor and control**. To use the saved setup, restart the app. To open the setup again, go to **Settings → Pool app setup**, and select **Open setup**.

![The setup, after a successful connection test](assets/webui-setup.png)

Options on the command line override the setup, and the setup shows them as read-only. In the Home Assistant add-on, change the connection in the add-on options. See [Saved settings](configuration.md#saved-settings) and the [Setup routes](#setup).

## The web UI

The UI is a single-page application that uses Alpine.js. The server supplies the files from the document root (`--doc-root`), and the browser does all the other work.

When the page opens, it does these steps:

1. It loads Alpine.js and Chart.js from the server. It does not use an external CDN.
2. It sends `GET /api/auth/check`. If the result is `401`, it shows the login screen.
3. It gets the current state from the REST API. Then it opens the WebSocket connections.
4. If the WebSocket connection stops, it gets the data from the REST API every 30 seconds.

The page opens `/ws/equipment` and `/ws/equipment/stats`, with `ws://` for HTTP and `wss://` for HTTPS. After a disconnect, it connects again. The time between attempts increases from 1 second to 30 seconds. If there is no message for 10 seconds, the page requests `/api/health`. If there is no answer in 5 seconds, it treats the connection as lost. While there is no connection, the controls are locked, and a banner shows the time of the values. If there is a token, the page sends it in the WebSocket subprotocols `['aqualink', 'bearer.<token>']`.

The [README](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/README.md) shows the dashboard. The UI also has these views: Trends for the recorded history (`--history-db`) and the [estimated energy use](#energy), Schedules for the app scheduler (`--schedules-file`), and Settings.

![The Trends view — temperature, water-chemistry, and equipment-runtime history](assets/webui-trends.png)

![The Schedules view — app-managed schedules with a list/timeline toggle](assets/webui-schedules.png)

![The Settings view — appearance (theme, accent, language, units) and server-side system preferences](assets/webui-settings-language.png)

<a id="simple-screen"></a>

### Quick Controls

Quick Controls is a screen for people who only want to use the pool or the spa. To open it, select the house icon in the top bar (on a phone, **More > Quick Controls**), go to **Settings > Quick Controls**, or add `#quick-controls` to the address. The earlier address, `#simple`, also operates.

![Quick Controls — pool and spa temperatures, the water state, the spa button, and equipment](assets/webui-simple.png)

- **Water.** The screen shows only a result if there are no problems. If a value is out of its limits, or if the chlorinator reports a problem, it tells you what is wrong. The limits are the "Bad" limits in **Settings**. The screen also lists the values that your system does not measure. Test those values by hand.
- **Start the spa.** One button sends the water to the spa and turns on the spa heater. It can also turn on other equipment that you select, such as a light. The screen then shows if the spa is heating or ready.
- **Turn off the spa.** One button turns off the spa heater, turns off the spa equipment such as jets, and sends the water to the pool. The screen shows each step. If a step does not finish, its name stays on the screen.
- **Equipment.** The screen shows lights, jets, and water features. It finds them by type and name.

Many pools have one filter pump for the pool and the spa, so the water goes to only one of them. The controller measures only the temperature of that water. The card of the other one then has a dashed border, and shows its last temperature in small text. While the spa is off, its card shows "Off" and has the button **Start the spa**. While the spa is on, the card of the pool shows "Spa active". To send the water to the pool again, use **Turn off the spa** on the card of the spa. If the pool and the spa each have a filter pump, the two temperatures stay on the screen. **Start the spa** and **Turn off the spa** then operate only the spa pump, and the pool continues to run.

![Quick Controls while the spa heats: the card of the pool shows "Spa active"](assets/webui-simple-spa.png)

The screen adapts to a pool, a spa, or both. When you open it for the first time, it shows what it found, and you confirm the equipment to show. In **Settings > Quick Controls**, you can select the equipment to show, the equipment to turn on with the spa, and the equipment to turn off with the spa. No equipment turns on with the spa until you select it. To change the order of the equipment on the screen, use the arrows beside each name. The server stores the selection and the order for all devices. A screen that is open shows a change after one minute at most. If the login is on, only an administrator can make it. Until then, all other persons and approved wall panels see the equipment that the screen finds by itself. A device can also start with this screen. The browser of that device stores this option, and the screen comes back after 5 minutes without a touch.

![Quick Controls in Settings: the order of the equipment, the equipment to show, and the equipment to turn on or off with the spa](assets/webui-simple-settings.png)

#### When something is wrong

Quick Controls shows one bar for the most important fault. The button **What to do** opens a screen with some steps that a person without training can safely do. The screen stays open until the person closes it, and it tells when the fault goes away.

![Quick Controls with the steps for water that does not move](assets/webui-simple-help.png)

| The bar | When it shows |
| --- | --- |
| The spa is too hot | The spa is on, and its water is above 40 °C (104 °F). |
| No connection to the pool | This device has no connection to the app. |
| The pool controller does not answer | The alert `serial_comms_loss` is active. The buttons are then off. |
| Is somebody working on the pool? | The controller is in Service mode or Timeout mode. |
| The water does not move | The pump is on, but the chlorinator reports "No flow" for one minute, or a heater reports its pressure switch. |
| The heater stopped | The alert `heater_fault` is active. |
| The chlorinator has a fault, or a device does not answer | The alert `chlorinator_fault` or `device_lost_comms` is active. |
| The spa did not start, or equipment did not change | The controller did not do a command from this screen. |
| The spa does not get warmer | The alert `spa_not_warming` is active. |

If the water needs attention, the button **What to do** is in the card of the pool.

If the steps do not help, **Get help** shows who to call, and the words to say. On a phone, one button makes the call, and a different button writes the message. To enter the name and the phone number, go to **Settings > Quick Controls > Who to call for help**. If the login is on, only an administrator can change them. All persons and wall panels that can open the app can read them.

Some normal behaviour looks like a fault. Examples are the pump that runs after heating, the hourly check of the water temperature, and the freeze protection. The bar then starts with "Nothing is wrong", and has no button.

To use this screen on a wall, see [Wall panels](panels.md).

The spa buttons use the circulation and heater commands, so they have the same requirements. See [Equipment](#equipment).

### Energy

The app calculates an estimate of the electricity use: the run time multiplied by the rated watts. It does not measure the power, and it sends nothing to the equipment. With a history database (`--history-db`), the app keeps the totals. Without one, the totals start again from zero each time the app restarts.

In **Settings → Energy**, enter the rated watts of each device. To see the cost, also enter a currency and a rate for each kWh. The rates are optional: without a currency and a rate, the app gives the energy but no cost. You can add other rates for specified days and times. The first applicable rate is used. If the end of a rate is not after its start, the rate continues after midnight. The dashboard then shows the current power and the use of today. The Trends view shows each of the last 30 days with its devices.

![The energy card in the Trends view, with one bar per day and the devices of the selected day](assets/webui-energy.png)

When you read the values, remember these points:

- They are estimates. Some devices do not use their rated watts all the time. Examples are a variable-speed pump, a heater, and a chlorinator.
- The app does not count time without data. This occurs when the app was off, when the bus was silent, or while the state of a device was unknown. The view marks such a day, and the actual use can be higher.
- The state of the filter pump comes from the OneTouch or iAqualink emulation. If the app emulates only the serial adapter (RSSA), it does not get this state, and records no energy for the pump.
- A new rate or a new value for the rated watts applies from that time. The app does not calculate the earlier days again.
- The app does not delete energy totals after `--history-retention-days`.

### Languages

The web UI has nine languages: English, German, Spanish, French, Arabic, Hebrew, Japanese, Simplified Chinese, and Yiddish. To select one, go to **Settings → Appearance → Language**. By default, the UI uses the language of the browser. The browser and the server store your selection, so it applies on all your devices. An [Arzopa wall panel](photo-frame-panel.md) has its own language.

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

The device list has two parts. **Emulated Devices** are the controllers that the app adds to the bus, such as an AqualinkTouch panel. **Actual Devices** are the real ones, with equipment such as a chlorinator, a heater or a pump, and the values that the app decodes. Equipment is in the list from its first reply after the app starts.

An iAqualink has two addresses on the bus: one for its screens (0x30 to 0x33), and one for its cloud link (0xA0 to 0xA3). An AqualinkTouch has only the first one.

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
- **Request size.** The maximum size of a request body is **10000 bytes**. For a larger body, the server returns `413` (code `request_too_large`) and closes the connection. `POST /api/backup/restore` accepts a maximum of 16 MiB from a user with `system.admin`.
- **Connections.** The server accepts a maximum of **1000** HTTP connections at the same time. The idle timeout is **30 seconds**.
- **Methods.** If a route does not support the method, the server returns `405 Method Not Allowed`. Some routes, such as the diagnostics routes, also return a JSON body, for example `{"error":"Method not allowed. Use GET."}`.
- **Content types.** JSON responses use `application/json`. Errors use `text/plain` or a JSON object `{"error":"..."}`, as shown for each route.

**Note:** In replay or developer mode, there is no serial adapter. The command routes (`POST`) then usually return `503` while `PoolConfiguration` is `Unknown`. This tells you that the system is not ready. It is not a fault.

The command routes also return `503`, and send nothing to the panel, while the panel is in service mode (alert `service_mode`) or timeout mode (alert `timeout_mode`), and while the app sends no commands because its replies reached the panel too late (alert `replies_paused`).

## Route reference by tag

These routes are available when the web server is enabled.

### Health

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/health` | `200` `{"status":"ok","uptime_seconds":N}` | For the health checks of Docker and Kubernetes. It **never requires authentication** and has no sensitive data. The `HEALTHCHECK` of the Docker image uses it. |
| GET | `/api/health/detailed` | `200` JSON / `503` when not ready | Shows if the app is ready, with the uptime, the version, and a check of each subsystem. Returns `200` when the app knows the pool configuration, and `503` before that. The `serial` check shows `disconnected` if there is no connection, and `no_data` if there is a connection but no data for 30 seconds. It has no effect on the status code. **Can require authentication.** For the serial and protocol counters, see `/metrics`. |

### Version

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/version` | `200` JSON | App and build data, and the uptime. `git_info.uncommitted_changes` is `true` if a **tracked source file was different from the commit** at the time of the build. It is `false` for a release. |

### Equipment

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment` | `200` JSON | Full state block (temperatures, chemistry, configuration, devices, stats, version). |
| GET | `/api/equipment/devices` | `200` JSON | Devices grouped as `auxillaries`, `chlorinators`, `heaters`, `pumps`. A group without devices is `null`. |
| GET | `/api/equipment/version` | `200` JSON | `fields[]`, `model_number`, `fw_revision`, `panel_time`, `clock_difference_minutes` (how far the clock of the panel is ahead of the server, null if not known). |
| POST | `/api/equipment/circulation` | `200` JSON | Set circulation mode (`pool`/`spa`/`spillover`). `400` (bad value), `409` (the previous command is still in progress, try again soon), `503` (no controller is available). For all other methods, the server returns `405`. |
| GET | `/api/equipment/commands/{command_id}` | `200` JSON | The result of an accepted command (see [below](#what-happened-to-an-accepted-command)). `404` (`code: "unknown_command"`) when the id is unknown. For all other methods, the server returns `405`. |
| POST | `/api/equipment/lights/{light_id}` | `200` JSON | Set the level of a dimmer (`brightness_percent`) the colour of a colour light, or the pattern of laminar jets (`light_pattern`). `400` (bad value), `404` (no such device), `422` (the device does not have this control), `409` (controller busy, try again soon), `503` (no controller can do it). See [Set the level or the colour of a light](#set-the-level-or-the-colour-of-a-light). |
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
| GET | `/api/equipment/spa-link` | `200` JSON | The functions of the Spa Link buttons, and the progress of a read or a change. |
| POST | `/api/equipment/spa-link` | `202` JSON | `read` / `assign` actions (see below). |
| GET | `/api/equipment/spaside-remotes` | `200` JSON | `remotes`, `assignments`, `requested`. |
| POST | `/api/equipment/spaside-remotes` | `200` JSON | `press` / `assign` actions (see below). |

### Setpoints

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/equipment/setpoints` | `200` JSON | `pool_setpoint`, `spa_setpoint`, `pool_setpoint_2`, `freeze_protect`, and the `possible` values of the last two. |
| POST | `/api/equipment/setpoints` | `200` JSON | `400` (bad value), `409` (the previous command is still in progress, try again soon), `503` (no controller is available), `500` (dispatch failed for any other reason). |
| GET | `/api/equipment/chemistry/controller` | `200` JSON | The settings of a ChemLink, the values that the panel accepts, and `can_edit`. |
| POST | `/api/equipment/chemistry/controller` | `200` JSON | Change the settings of a ChemLink. `400` (unknown setting, or a value that the panel does not accept), `409` (the panel is busy, try again soon), `503` (no controller can do it). |
| POST | `/api/equipment/chlorinator` | `200` JSON | `400` (bad body), `409` (the previous chlorinator command is still in progress, try again soon), `503` (no chlorinator is available). |

### Diagnostics

| Method | Path | Success | Notes |
|---|---|---|---|
| GET | `/api/diagnostics/emulated-devices` | `200` JSON | Per-device diagnostics array (emulated). |
| GET | `/api/diagnostics/actual-devices` | `200` JSON | Per-device diagnostics array (bus-discovered), with equipment that replies, such as a chlorinator, and its decoded values. |
| GET / POST | `/api/diagnostics/logging` | `200` JSON | GET returns channels + levels; POST sets a level. |
| GET | `/api/diagnostics/options` | `200` JSON | `options[]` of `{name, short_name, description}`. |
| GET | `/api/diagnostics/mqtt` | `200` JSON | `enabled` + MQTT connection diagnostics. |
| GET | `/api/diagnostics/matter` | `200` JSON | `enabled` + Matter sidecar status (cached). |
| GET / POST | `/api/diagnostics/aux-rediscovery` | `200` JSON | GET returns `{in_progress, last_cleared_count}`; POST clears all automatically detected auxiliaries and starts discovery again. It does not change slots that you forced present. `409` discovery is already in progress, or the controller is not active; `503` no OneTouch controller. POST requires `system.admin`. |
| GET / POST | `/api/diagnostics/recording` | `200` JSON | GET returns `{recording, file, bytes}`; POST starts/stops. `400` bad body / rejected filename; `409` already/not recording; `503` no recorder (dev-mode/replay). |
| GET | `/api/diagnostics/recording/captures` | `200` JSON | `captures[]` of `{name, bytes, modified}` — the finished captures on the server, newest first. |
| GET | `/api/diagnostics/recording/captures/{filename}` | `200` file | Downloads one capture (`Content-Disposition: attachment`). `400` rejected filename; `404` unknown capture; `413` larger than the 64 MiB download limit. |
| GET / POST | `/api/diagnostics/profiling` | `200` JSON | GET reports `{enabled, running, backend, available}`; POST controls it (`start`/`stop`/`select`) until the next restart. For Tracy, `start` opens its port, which has no password. `400` (bad body), `409` (no backend in this build), `503` (no controller). |

The read-only diagnostics routes accept only `GET`. For other methods, the server returns `405` with a JSON body.

**Captures.** The server writes a recording to the capture directory (`--capture-directory`, default `<cwd>/captures`). The `filename` must be a `*.cap` name without a path. The download route uses the same rule, so these routes cannot read or write other files. The responses do not show the directory. The list includes only the files that you can download. `modified` is the number of seconds since the Unix epoch. `GET` requires `diagnostics.view`, and the recording `POST` requires `system.admin`. See [Serial record / replay](RECORD_REPLAY.md).

### History

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/alerts` | `200` JSON | `405` if not `GET`. |
| GET | `/api/alerts/webhook` | `200` JSON | Result of the last webhook request: `pending` and `last_delivery` (`ts`, `ok`, `http_status`, `error`). Requires `system.admin`. |
| POST | `/api/alerts/webhook` | `202` | Sends a test notification. `409` if there is no webhook URL. Requires `system.admin`. |
| GET | `/api/history/series` | `200` JSON | `503` when history is disabled; `404` unknown key; `400` if `to` < `from`. |
| GET | `/api/history/export` | `200` CSV | The same as above. Also `400` without a `key` or with an unknown `resolution`, and `413` for more than 200,000 rows. |
| GET | `/api/energy` | `200` JSON | `503` if the energy service did not start; `400` incorrect date range. See [Energy](#energy). |

### Schedules

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/schedules` | `200` array | `503` when scheduler disabled. |
| POST | `/api/schedules` | `201` JSON | `400` incorrect body, or an enabled one-time schedule with a time in the past; `503` disabled. |
| GET | `/api/schedules/{uuid}` | `200` JSON | `404` unknown; `503`; `400` missing uuid. |
| PUT | `/api/schedules/{uuid}` | `200` JSON | `400`, `404`, `503`. |
| DELETE | `/api/schedules/{uuid}` | `204` | `404`, `503`. |
| POST | `/api/schedules/{uuid}/promote` | `200` `{status:"queued", schedule}` | `404` unknown; `409` panel busy (try again soon), or `reason` `promotion_pending` / `already_on_controller`; `422` no on/off complement, a disabled schedule, a non-button action, a schedule that is not weekly, or `reason` `ambiguous_name`; `400` not representable (`blockers[]`); `503`. |
| GET | `/api/controller/schedules` | `200` `{status, active_group, auto_switch, revision, reading, unread_programs, schedules[], filtration}` | `503` when the store is unavailable. |
| POST | `/api/controller/schedules/refresh` | `200` `{status:"queued", command_id}`. A panel reads the programs again. Send `GET` until `reading` is false. If a read is already in progress, the app does not start another one, and the answer is `{status:"reading"}`. | `409` panel busy with a different request (try again soon); `503` no panel can read them. |
| POST | `/api/controller/schedules` | `200` `{status:"queued", schedule}` | `400` bad body / not representable (with `blockers[]`); `409` controller busy (try again soon); `422` `reason` `ambiguous_name`: two or more auxiliaries have this name, and the panel shows only names; `503` no writer. |
| PUT | `/api/controller/schedules/{id}` | `200` `{status:"queued", schedule}`. If only `filtration_run` changes, the panel gets no command, and the `status` is `saved`. | `404` unknown id; `400` bad body / not representable (with `blockers[]`) / changed `target`; `409` controller busy (try again soon); `500` cannot save; `503` no writer. |
| DELETE | `/api/controller/schedules/{id}` | `200` `{status:"queued"}` | `404` unknown id; `409` controller busy (try again soon); `503` no writer. |
| POST | `/api/controller/schedules/{id}/adopt` | `200` `{status:"queued", command_id, schedules[]}`. The server saved two app schedules, and deletes the program from the controller. | `403` no entitlement to control the device; `404` unknown id; `409` panel busy (try again soon); `422` on and off times are equal, or `reason` `ambiguous_name`; `500` cannot save; `503` no scheduler or writer. |

There are two types of schedule:

- **App schedules** (`/api/schedules`) are actions that the app does at a specified time or
  condition.
- **Controller schedules** (`/api/controller/schedules`) are the built-in programs of the
  controller, with a start time and a stop time.

The web UI shows the two types in one list and in one timeline. The timeline shows an overnight
program in two parts: the evening on its start day, and the morning on the next day. An arrow in each
part points to the other day. A controller
program can operate each day, on weekdays, at weekends, or on one day of the week. For the design, see
[schedules-design.md](schedules-design.md).

**Filtration runs.** The panel can stop the filter pump before the end of its program. This
occurs when a heater is enabled and the water has its set temperature, or when the program of a
heater ends. The water then gets less filtration, and a salt chlorinator makes less chlorine.

To prevent this, edit the program of the filter pump on the Schedules page, and select
**Sanitisation filtration run**. If the panel stops the pump too early, the app switches it on
again after approximately one minute. It is off by default, and you must set it for each program.
The app must operate during the program, with `--schedules-file` set. In the Home Assistant app, set
`enable_scheduler` to on.

If a program of a pool heater overlaps the program of the pump, the Schedules page shows a note at
the program of the pump, unless you marked it as a filtration run.

The app does not start the run, and it obeys a person:

- If you switch the pump off in the app, it stays off until the next run.
- If you switch the pump off at a OneTouch or in the iAqualink app while a heater cools down, it also
  stays off. The panel answers with "Pump will remain on during heater cool down.", and the app reads
  this message.
- If you switch the spa off, the run continues. The panel first cools the heater, and then goes back
  to the pool.
- If the pump stops and there is no cause from a heater, the app thinks that a person did it.
  The pump stays off until the next run.
- In Service or Timeout mode, the app does not switch the pump.

> **CAUTION:** If the panel sends no such message, the app cannot see that a person switched the
> pump off during a cooldown, and it can switch the pump on again. Use this app to switch it off.
> Before you do work on the pump, set the panel to Service mode and disconnect the power.

If you change the program at the panel, read the programs again on the Schedules page, and set the
mark again.

**App schedules.** There are four types of trigger:

| Type | Fields |
|---|---|
| Weekly | `days_of_week` and `time_local` at the top level, and no `trigger`. |
| One-time | `trigger: {type: "once", date, time_local}`. The app disables the schedule after it operates. If the app was off at that time, the schedule can operate a maximum of 10 minutes late. |
| Sunrise or sunset | `trigger: {type: "sun", event, offset_minutes, days_of_week}`. `event` is `sunrise` or `sunset`, and `offset_minutes` is from -360 to 360. |
| Threshold | `trigger: {type: "threshold", reading, op, value, unit, margin, hold_minutes}`. The schedule operates one time when the reading passes the value and stays there for `hold_minutes` (default 5). It can operate again after the reading goes back by `margin` (default 1 degree or 100 ppm). |

A schedule can also have `conditions`, with a maximum of 8 comparisons. All of them must be
true at the time of the schedule. Example:
`{reading: "air_temp", op: "above", value: 18, unit: "C"}`. The readings are `air_temp`,
`pool_temp`, and `spa_temp` (unit `C` or `F`), and `salt` (unit `ppm`). A weekly schedule
with conditions has its `days_of_week` and `time_local` in `trigger: {type: "weekly", …}`.

A reading can be missing, stale, or from a body of water that does not circulate. A
condition is then false, and a threshold schedule does not operate. The first reading after
the app starts, or after a change to the schedule, does not start a threshold schedule. There
is no limit on the age of the salt reading. The app uses the last level that the chlorinator
reported.

A schedule has one `action`. A scene has a maximum of 10 `actions`. These are the types of
action:

| Type | Field |
|---|---|
| `button_on`, `button_off`, `button_toggle` | `target_id`: device id from `GET /api/equipment/buttons`. `target`: the label, for people |
| `pool_setpoint`, `spa_setpoint` | `value`: 1 to 104 |
| `chlorinator_percent` (pool), `spa_chlorinator_percent` | `value`: 0 to 100 |
| `chlorinator_boost_on`, `chlorinator_boost_off` | none |
| `heater_on`, `heater_off` | `target`: `pool`, `spa` or `solar` |
| `circulation_mode` | `target`: circulation mode |

The id identifies the device, so a schedule stays correct if you change the label on the panel. If you
send only `target`, the app finds the device by its label, and adds the id when it has run for 15
minutes. If two or more auxiliaries have this label, the action does not run, and the result is
`ambiguous_name`: send `target_id`. The same applies to schedules from older versions.

Heater and circulation actions require the RS serial adapter connection. Without it, the
result is `no_controller`.

For a heater or a separate spa pump, `button_on` and `button_off` require an emulated OneTouch, or an iAqualink panel that shows the button. The RS serial adapter does not send them. The OneTouch first reads the state on the panel, and presses the button only if the state must change.

The app sends the actions of a scene in the given order. Before each action, the controller
must accept the previous one. Each action has its own retry time of 5 minutes. If the
controller refuses an action, the scene stops, and the actions before it stay in effect. The
app examines the conditions only before the first action.

Sunrise and sunset require the `location` of the pool (`{latitude, longitude}`) in the
preferences, or in **Settings → System preferences** in the web UI. The app calculates the
times itself, with an accuracy of approximately one minute. It does not send the location to
other services. All persons who can read `/api/preferences` can read the location.

`next_run_local` is the next time of the schedule, in the local time of the server. It is null
if the schedule is disabled or has no next time. All schedule times use the time zone of the
server, so [set the time zone](configuration.md#time-zone) of a container.

After a schedule operates, it has a read-only `last_result`: `{status, at, reason?, action?}`.
`at` is in Unix seconds. `action` is the position of the action in a scene for this status. The
web UI shows this result in the schedule list as the last run.

| `status` | Meaning |
|---|---|
| `accepted` | A controller accepted the command. The result is not known yet. |
| `applied` | The panel reported the requested state. |
| `unconfirmed` | The app sent the command, but the panel did not report the requested state (see [What happened to an accepted command](#what-happened-to-an-accepted-command)). |
| `retrying` | All the applicable controllers were busy. The app tries again each 5 seconds, for a maximum of 5 minutes. |
| `busy` | The controllers were busy for the full 5 minutes, and the app did not send the command. |
| `suppressed` | The panel was in service or time-out mode. The app does not do the schedule later. |
| `superseded` | A later schedule sent a command to the same equipment during the retry time. |
| `missed` | A one-time schedule was more than 10 minutes late, because the app was off. |
| `skipped` | A condition was false (`condition_not_met`) or its reading was not available (`reading_unavailable`). |
| `failed` | The controller rejected the command. `reason` is `device_not_found`, `no_controller`, `unknown_equipment_type`, `invalid_value`, or `ambiguous_name` (two or more auxiliaries have the label, and the action has no `target_id`, or the only controller finds equipment by name). If `reason` is `not_sent`, a controller accepted the command, but the app did not send it. |

For a scene, the result is that of its worst action. If the app restarts, or if you edit the schedule, before the result is known, the status stays `accepted`.

**Controller schedules.** `status` is `available`, `pending_capture` (no panel showed the
programs yet), or `unsupported` (no connected panel can read them). An emulated AqualinkTouch or
OneTouch reads the programs at startup and on request (`/refresh`). A OneTouch opens each
equipment page in turn, so it can take a minute, and the app cannot use the OneTouch menu for
other commands in that time. `reading` is true during a reading, and `revision` increases after
each successful one. A OneTouch gives only the first program of each equipment item. `unread_programs` is the number of the others.

The controller has two program groups (A and B), and only one is active. `active_group` is the
name of the active group, and each program has its `group`. The app can read only the programs
of the active group. `auto_switch` tells you if the controller changes the active group by
date. It is `null` until an AqualinkTouch shows its Program Group page.

When you write a controller schedule, the app uses the Program menu of the panel. This
takes time. A `200` tells you only that the change is in the queue, so use `GET` to see the
result. An edit cannot move a program to different equipment. A OneTouch can edit or delete
only the program that its screen shows. If the equipment has more than one program and the
request is for a different one, the app stops the change and writes it to the log. The app also
refuses a change through a OneTouch if the panel lists more than one item with that name. If the
panel starts a new session while the fast touch panel shows the programs, the app uses a OneTouch
for changes until a read completes normally. If the
controller cannot store the schedule, the server returns `400` with a list of `blockers`. For
the protocol, see [iaq_schedule_protocol.md](iaq_schedule_protocol.md).

### Preferences

| Method | Path | Success | Other codes |
|---|---|---|---|
| GET | `/api/preferences` | `200` JSON | `503` when the service is unavailable. |
| PUT | `/api/preferences` | `200` JSON | `400` (invalid JSON or apply failure), `503`. `matter_sensors` has the [optional sensors for Matter](MATTER.md#optional-sensors). The server merges the `ui` object at its top level. To delete a `ui.*` key, set it to null. `aux_presence_overrides` (aux id to `"present"`\|`"absent"`) applies immediately. To change only one slot, use `PUT /api/equipment/aux-slots/{aux_id}`. `tracy` (`true`, `false`, or `null` for the default) turns the [Tracy profiler](profiling.md) on or off immediately. |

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
| POST | `/api/auth/proxy` | open | **Sign-in through a reverse proxy.** Available only with `--auth-provider-proxy`. The request has no body. The server uses the identity headers from the trusted proxy, and returns a `{access_token, refresh_token, session_id, token_type:"Bearer"}` session. `401` if the request does not come from a trusted proxy, or if the user header is missing, repeated, or longer than 256 characters. `403` if the account is disabled, or if the server cannot create it (there is no administrator yet). See [SECURITY.md](SECURITY.md#sign-in-through-a-reverse-proxy). |
| POST | `/api/auth/oidc/start` | open | **Sign-in through OpenID Connect.** Available only with `--auth-provider-oidc`. The request has no body. The response is `{authorization_url, state}`. The client stores `state`, and then sends the browser to `authorization_url`. `502` if the server cannot connect to the provider, or if the provider setup is incorrect. The log gives the reason. |
| POST | `/api/auth/oidc/finish` | open | Send the `{code, state}` from the provider to get a `{access_token, refresh_token, session_id, token_type:"Bearer"}` session. Before this, the client **must** make sure that `state` is the same as the value that it stored. If it does not, an attacker can sign in the user to the account of the attacker. `401` if the sign-in is unknown, expired, or already used, or if the provider refused it. `403` if the account is disabled, or if the server cannot create it. |
| POST | `/api/auth/pin` | open | **Kiosk PIN login:** send `{pin}` to get a `{access_token, refresh_token, session_id, token_type:"Bearer"}` session in the group that the administrator selected. `401` if the PIN is incorrect or disabled; `429` (`Retry-After: 900`) after too many failures. |
| POST | `/api/auth/pairing` | open | **Wall panel:** ask for access without a keyboard. The request has no body. `201` with `{request_id, code, expires_in}`. The panel shows `code` and keeps `request_id` secret. `429` if too many panels wait. |
| POST | `/api/auth/pairing/claim` | open | Send `{request_id}` until an administrator decides. The response is `{status:"pending"}` or `{status:"approved", token}`. The token is an API key, and the server gives it one time only. `404` if the request is refused, too old, or already collected. |

### Guest mode

`/api/auth/me` also returns `kiosk_enabled`, so that the login screen can show the PIN field. `proxy_sign_in` is true if `POST /api/auth/proxy` can accept the headers of this request. `oidc_enabled` is true if sign-in through OpenID Connect is available. The entitlements of the **Guest** group control what visitors can do without a login. To change them, use `POST /api/groups`. For example, with `equipment.view`, visitors can see the dashboard. These routes control the kiosk PIN:

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/kiosk` | `system.admin` | Returns `{enabled, target_group}`. It does not return the PIN. |
| PUT | `/api/kiosk` | `system.admin` | Set the PIN from `{pin, target_group}`. This stops the existing kiosk sessions. `400` if the PIN has fewer than 4 characters or the group is unknown. `204` on success. |
| DELETE | `/api/kiosk` | `system.admin` | Disable the kiosk PIN, delete it, and stop all kiosk sessions. `204`. |

Kiosk sessions show in `/api/sessions` with the subject id `kiosk`, and an administrator can stop them. They do not have `prefs.self`, because a shared device has no preferences of its own.

### Wall panels

These routes are the administrator's side of `/api/auth/pairing`. In the web UI, use the Kiosk tab of the Administration view. See [Wall panels in SECURITY.md](SECURITY.md#wall-panels).

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/pairing` | `system.admin` | The panels that wait: `{requests:[{code, peer_ip, expires_in}]}`. |
| POST | `/api/pairing` | `system.admin` | Decide about one panel: `{code, approve, label, target_group}`. `label` and `target_group` are necessary only for an approval. The panel gets the entitlements of the group, and follows later changes to it. `400` if a field is incorrect, or if the group does not exist, does not have `equipment.view`, or has `system.admin`. `404` if no panel waits with this code. |

These routes show and manage the kiosks and wall panels. The app never connects to a panel: the panel reports, and gets the request in the answer. In the web UI, use the card **Kiosks and wall panels** in Settings, or the Kiosk tab of the Administration view. See [Find, lock, or remove a panel](panels.md#find-lock-or-remove-a-panel) and [Upgrade from Aqualink Automate](photo-frame-panel.md#upgrade-from-aqualink-automate).

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/wall-panels` | `system.admin` | `{software_version, panels:[{id, name, kind, approved, locked, same_address, peer_ip, version, phase, percent, problem, online, seen_seconds_ago, upgrade_waits}]}`. |
| POST | `/api/wall-panels` | `system.admin` | Ask the panel `{id}` to install the version of the app. `202` with `{version}`. `404` if the panel is not in the list, `409` if it does not report at this time, or if it is a browser. |
| PATCH | `/api/wall-panels/{panel_id}` | `system.admin` | `{name}`, `{locked}` or both. `204`. `409` if you lock a panel that has no key and has your own network address. |
| DELETE | `/api/wall-panels/{panel_id}` | `system.admin` | Remove the panel from the list, and revoke its key. `204`. `409` if it has no key and reports at this time. |
| POST | `/api/wall-panels/report` | `equipment.view` | For the software of a panel, and for browsers that always show the app: `{id, kind, version, phase, percent, problem, handled}`. `kind` is `panel` (default) or `browser`. `200` with `{upgrade}`, which is null or `{request, version}`. |

If a panel is locked, each request that changes something gets `403` with the code `panel_locked`, and `/api/auth/me` shows `locked: true`.

### Backup and restore

These routes do the same as the [backup and restore options](configuration.md#backup-and-restore-options). That section gives the contents of a backup. In the web UI, use the Backup tab of the Administration view.

| Method | Route | Requires | Description |
|---|---|---|---|
| GET | `/api/backup` | `system.admin` | `{secrets_allowed, restore_allowed, pending_restore, last_restore}`. `pending_restore` is the restore for the next start, and `last_restore` is the result of the last one. They can be `null`. |
| POST | `/api/backup` | `system.admin` | Returns the backup file. With `{passphrase}` (minimum 12 characters), the server encrypts the file and includes the secrets. |
| POST | `/api/backup/restore` | `system.admin` | Examine a backup: `{backup, passphrase?, keep_schedules_enabled?, confirm?}`. `backup` is the content of the file. The response lists the sections that a restore replaces. With `confirm: true`, the server keeps the backup and restores it at the next start. `422` if the backup is not valid or the passphrase is incorrect. |
| DELETE | `/api/backup/restore` | `system.admin` | Cancel the restore for the next start. `204`. |

The app does the restore at its next start, before the services load, because the services keep the current data in memory. The app cannot restart itself.

With `--auth-mode disabled`, all persons who can connect to the API can use these routes. `POST /api/backup` then never returns secrets or authentication data, and does not accept a passphrase. The restore routes return `403`. As an alternative, use the command line.

### Setup

These routes set the connection to the controller and the primary services. The server stores them in the [saved settings](configuration.md#saved-settings) for the next start. If the app cannot open the serial port at startup, the web server still operates. You can then use these routes to correct the port.

| Method | Route | Requires | Description |
|---|---|---|---|
| GET | `/api/setup` | `system.admin` | `{needed, connected, connection_error, messages_received, change_blocked, restart_required, locked, settings}`. `needed` is true until the app receives the first message from a controller. `locked` lists the groups that are set on the command line. |
| PUT | `/api/setup` | `system.admin` | Save the groups in the body: `{connection?, emulation?, mqtt?, history?, schedules?}`. If you send a new `connection`, also send `emulation`. The settings apply after a restart. `409` for a locked group; `422` if the app cannot start with the settings. |
| GET | `/api/setup/serial-ports` | `system.admin` | `{ports: [{name, description}]}`: the serial ports of the computer. |
| POST | `/api/setup/test` | `system.admin` | Listen on a connection for a maximum of 10 seconds: `{type: "local", serial_port}` or `{type: "network", remote_serial_port, transport}`. The response is `{outcome, detail, bytes_received, messages_received}`. The test does not send data to the controller. |

With `--auth-mode disabled`, all persons who can connect to the API can use the setup until the app receives the first message from a controller. After that, `PUT /api/setup` and `POST /api/setup/test` return `403`. A person thus cannot change the connection of an installation that operates.

**Panel features.** These routes select the features that [depend on the revision of the panel](configuration.md#features-and-the-revision-of-the-panel).

| Method | Route | Requires | Description |
|---|---|---|---|
| GET | `/api/panel-features` | `system.admin` | `{revision, can_send, change_blocked, restart_required, features}`. Each feature has `{id, minimum_revision, support, evidence, evidence_revision, disturbs_iaqualink, selected, active, locked}`. |
| PUT | `/api/panel-features` | `system.admin` | Save selections for the next start: `{features: {<id>: "auto" \| "on" \| "off"}, accept_risk}`. `409` with the code `risk_not_accepted` if you turn on a feature without `accept_risk: true`, and the panel is not known to support it or it disturbs a real iAqualink; `409` for a locked feature; `422` if the app cannot start with the selections. |

### Administration

These routes are available only with `--auth-mode enabled`. Most of them require `system.admin`. Users with `prefs.self` can change their own password and sessions. The server returns `401` without a login, and `403` without the entitlement.

| Method | Path | Entitlement | Behaviour |
|---|---|---|---|
| GET | `/api/users` | `system.admin` | List the accounts (id, username, groups, `provider`, `provider_groups`, direct entitlements, disabled, tokver). `provider` is `Local`, `Proxy`, or `Oidc`. `provider_groups` has the app groups that come from the provider. |
| POST | `/api/users` | `system.admin` | Create an account from `{username, password, groups?, direct_entitlements?}`. `400` short password or unknown entitlements; `409` the username already exists. |
| GET | `/api/users/{user_id}` | `system.admin` | Get one account. `404` unknown. |
| PUT | `/api/users/{user_id}` | `system.admin` | Change `username`, `groups`, `direct_entitlements`, or `disabled`. `disabled:true` also stops all the sessions of the user. `409` if the username already exists, or if this is the last administrator. |
| DELETE | `/api/users/{user_id}` | `system.admin` | Delete the account, its sessions, and its preferences. The audit trail stays. `409` for the last enabled administrator. |
| PUT | `/api/users/{user_id}/password` | `prefs.self` | Set a password. An administrator can set all passwords, and other users only their own (`403`). This stops all the sessions of the user. `400` if the password has fewer than 12 characters. `409` for an account that signs in through a provider. |
| GET | `/api/groups` | `system.admin` | List groups (name, entitlements, `built_in`). The built-in groups are Everyone, Guest, Administrators, and Wall panels. |
| POST | `/api/groups` | `system.admin` | Create or change a group from `{name, entitlements}`. `400` if an entitlement is unknown. |
| DELETE | `/api/groups/{group_name}` | `system.admin` | Delete a group. `404` unknown; `409` for a built-in group. |
| GET | `/api/entitlements` | `system.admin` | List all the entitlements that you can assign (`{"actions":[...]}`). |
| GET | `/api/signin-providers` | `system.admin` | Read the setup of single sign-on. `proxy` and `oidc` each have `enabled`, `options[]` (`{name, value}`, without the client secret), and `groups[]` (`{provider_group, app_group, exists}`). An empty `provider_group` applies to all users. `oidc.last_failure` is `{reason, time_unix}`, or `null` after a successful sign-in. |
| GET | `/api/apikeys` | `system.admin` | List the API keys (id, label, entitlements, group, expiry, last used, revoked), without the secrets. Only the key of an approved wall panel has a `group`. |
| POST | `/api/apikeys` | `system.admin` | Create a key from `{label, entitlements, expiry_unix?}`. The `201` response has the `secret` (`aak_...`) and a `warning`. The server **shows the secret only one time**. `400` missing label or incorrect entitlements. |
| DELETE | `/api/apikeys/{key_id}` | `system.admin` | Revoke a key. It stays in the list with the revoked mark. `404` unknown. |
| GET | `/api/sessions` | `prefs.self` | List the active sessions. An administrator sees all sessions, and other users only their own. |
| DELETE | `/api/sessions/{session_id}` | `prefs.self` | Stop one session. An administrator can stop all sessions, and other users only their own. For the session of a different user, the server returns `404`. |

**Preferences for each user.** With a login, `GET` and `PUT /api/preferences` use the preferences of the user for `temperature_units`, `theme`, `accent`, and `chemistry_bands`. `GET` returns the global values with the changes of the user. All other fields are for the full system (for example, alert limits, history retention, energy rates, and labels), and `PUT` requires `system.admin` for them (`403` without it). Without a login, there are only global preferences. The browser then keeps the units, theme, and accent.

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
    "freeze_protect": null,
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
    },
    "controller": null
  },
  "configuration": {
    "pool_configuration": "PoolOnly",
    "configuration_source": "DataHub",
    "freeze_protection_active": false,
    "onetouch_buttons": [ { "id": 2, "label": "Spa Mode", "is_on": false } ],
    "equipment_mode": "Normal",
    "matter_sensors": [],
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

- `freeze_protect` is the set point of the freeze protection, and not a measured temperature. It is `null` until the OneTouch or the AqualinkTouch shows its Freeze Protect page.
- `matter_sensors` has the [optional devices and sensors for Matter](MATTER.md#optional-sensors) that the user selected in **Settings**.
- `salt_ppm` can be `0`. The server does **not** change it to null.
- `orp_mv` and `ph` are `null` when the panel reports `0`, because there is no sensor.
- `chlorinator` is `null` if the app did not discover a chlorinator (SWG).
- `controller` has the settings of a Jandy ChemLink: `orp` and `ph`, each with the target, the alert limits, the feeder and the next cleaning. The fields are in the `ChemistryController` schema of `swagger.yaml`. It is `null` until the app sees the settings, and after the ChemLink does not reply for 30 seconds. The panel reads the settings only when the ChemLink connects, and sends them again when you change one at the panel. If the app starts later, it cannot see them, and does not ask for them. It thus keeps the last known settings in the equipment cache (`--equipment-cache-file`), and shows them when the ChemLink replies, with `cached` set to `true` in `orp` and `ph`. A person can change them while the app is off, so show them as "last known". The first time, the app shows the settings after the next change, or after the panel or the ChemLink restarts. To change them from the app, turn on `--jandy-chemlink-editing` (see [POST /api/equipment/chemistry/controller](#post-apiequipmentchemistrycontroller)). We know the meanings from the simulator of the manufacturer, and did not compare them with a real ChemLink.
- `generating_percent` is the output **at this moment**. It is `0` when the cell does not operate.
- `generating_reason` is the reason for the output: `Generating`, `Off` (the setpoint is 0%), `PumpOff` (no filter pump operates), `NoFlow` (a pump operates, but there is no water flow), `Fault` (a warning or an error), `Idle` (the reason is not known), or `Unknown` (there is no data yet).
- `health` is the most important health condition of the cell. More than one condition can be active at the same time, and `health_flags` lists all of them. Hardware conditions are more important than chemistry conditions, and chemistry conditions are more important than maintenance conditions.
- `setpoint_percent` is the **configured target** for the active body. If there is no target, it is the last known output.
- `setpoints_cached` is `true` when the setpoints come from the equipment cache (`--equipment-cache-file`) and the panel did not confirm them yet. A person can change them at the panel or in iAqualink while the app is off, so show such a value as "last known".
- `expected_auxillary_count` and `expected_power_center_count` come from the model of the panel. A panel with two or more power centers can have more remote ones than its model counts: an RS-16 counts two, and takes C and D. The app adds one, with 8 auxiliaries, when its board answers the panel.
- `validation` is `null` until the app reads the full configuration at startup. If the auxiliaries do not agree with the panel model, the app waits up to 2 minutes more, because the panel can report some of them later. The spelling of `expected_auxillary_count`, `expected_auxillaries`, and `discovered_auxillaries` is the correct field name.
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
      "device_type": "Pump",
      "pump_type": "FilterCirculation",
      "controllable": true
    }
  ]
}
```

`pump_type` and `body_of_water` are present if the app knows them. The filter pump has the `pump_type` `FilterCirculation`.

A variable-speed pump also has `rpm`, `power_watts`, `flow_gpm`, and `readings_last_updated` (Unix seconds). These are the values that the pump reports. When a pump starts, it can run faster than the set speed to prime (example: a Pentair IntelliFlo at 3450 rpm). They are here, on the single-button route, and in `devices.pumps` of `GET /api/equipment`. The four values are `null` until the pump reports, and again when it stops reporting. If a pump is off but reports, it sends `0`. At this time, the app reads only Pentair variable-speed pumps. We did not compare the readings with a real pump.

A heater that reports on the RS-485 bus (Jandy LX, LXi, or heat pump) adds `heater_running`, `heater_cooling` and `heater_faults` to its panel entry, in the same places. `heater_cooling` is `true` while a heat pump cools the water. `heater_running` comes from the heater, and `status` comes from the panel. `heater_faults` lists all the active faults, and is empty if there are none. If a heater stops reporting for 30 seconds, the three fields are `null`. One gas heater heats the pool and the spa, so `Pool Heat` and `Spa Heat` show the same faults. `heater_running` is `true` only for the one that the panel asks the heater to heat. The report of a heat pump is on `Heat Pump` or `Chiller`, the name that the panel gives it. The meanings of the faults come from the simulators of the manufacturer. We did not compare them with a real heater. How a heat pump reports that it cools comes from logs of the AqualinkD project.

`controllable` is `false` for the types `Chlorinator` and `Unknown`, and for a `Light` without a link to its relay.

A `Light` is an RS-485 colour-light controller (bus ids `0xF0`–`0xF4`), such as Jandy Infinite WaterColors. A light on an aux relay is an `Auxillary`. A `Light` gives you the state. We did not test this with a real light controller: how it reports comes from logs of the AqualinkD project. The panel switches these lights through the data cable, and the app can only read them. If an aux relay supplies power to the controller, link the light to that relay with `--jandy-light-aux-map` (see [configuration.md](configuration.md)). The app then sends a toggle of the light to the relay. Without the link, `POST /api/equipment/buttons/{id}` for a light returns `422`.

An auxiliary that the panel reports as a dimmer or a colour light has the field `light_type` (`Dimmer` or `ColourLight`). Its type stays `Auxillary`, and you switch it as before. A dimmer also has `brightness_percent` (0 to 100). It is `0` while the dimmer is off, and `null` while the level is not known. For a colour light on a relay, `light_model` is the make that you selected in the panel (`JandyColors`, `SamSal`, `ColorLogic`, `JandyLed` or `IntelliBrite`), and `light_patterns` lists its colours. Its `light_pattern` is always `null`, because the panel does not report the colour. An RS-485 colour-light controller has `light_type` `ColourLight` and `brightness_percent`. A light on a plain relay has none of these fields, because the panel does not tell it apart from other equipment. The app reads the level from the Equipment ON/OFF page of the OneTouch, and from the iAqualink status. The training emulator of the manufacturer (T.0.1) confirms the OneTouch page. We did not compare the iAqualink status with a dimmer. In the response of `GET /api/equipment/buttons`, `light_settable` tells you if the app can set the level or the colour now.

A laminar pulse controller (LPC4, bus id `0x90`) is a `Light` with the label `Laminar Pulse` `light_type` `Laminar`, and the field `light_pattern`. `light_patterns` lists its patterns: `NoPulse`, `TimedSlow` (a pulse each 8 seconds), `TimedMedium` (4 seconds), `TimedFast` (1 second), `RandomGroup`, `RandomSingle`, `PatternSlow` or `PatternFast`. `status` is `Off` for `NoPulse` and `On` for the others. It does not tell you if the lights have power. The panel sends the pattern only when an auxiliary has the label `Laminar Plsr`. If it stops for 30 seconds, `light_pattern` is `null` and `status` is `Unknown`. To select a pattern from the app, turn on `--jandy-laminar-pattern`. The meanings come from the simulator of the manufacturer.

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
{ "id": "1f3c-...-uuid", "label": "Filter Pump", "status": "Off", "command": "toggled", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" }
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

### What happened to an accepted command

A `200` from a command route tells you only that a controller accepted the command, and not that the panel did it. The app monitors each accepted command until it knows the result. The response to an accepted command has a `command_id`. For a route with more than one field (`setpoints`, `chlorinator`, `iaq`), the id is in the object of each accepted field. The controller schedule routes and `POST /api/schedules/{uuid}/promote` also return it.

Use the id in one of these ways:

- Wait for the `CommandOutcome` event with that `command_id` on `/ws/equipment`. The server sends it one time, when the command gets to a final state. It can come before the HTTP response.
- Request `GET /api/equipment/commands/{command_id}`. The app keeps a minimum of the last 64 commands, until it restarts.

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

The times are in Unix seconds. `sent_at` and `finished_at` are `null` until they are known. The `recent_commands` list of a controller (`GET /api/diagnostics/emulated-devices`) shows the same states:

| `state` | Meaning |
|---|---|
| `Queued` | A controller accepted the command. The result is not known yet. |
| `Applied` | The panel reported the requested state. |
| `Unconfirmed` | The app sent the command, but the panel did not report the requested state in 60 seconds (15 minutes during a [heater cooldown](#heater-cooldown)). Some commands never have a report (for example, a page button). |
| `Failed` | The app did not send the command, or the panel shows a different chlorinator level after it. `detail` gives the reason. |

A command is `Applied` only when the panel reports the state. The app can show a value before the panel confirms it, for example a new chlorinator target. That is not sufficient. If the command ends as `Failed`, the app shows the value from before the command again. The app never sends a command again automatically, because a second toggle cancels the first. The only exception is a chlorinator level on the AqualinkTouch pages: if the panel then shows a different level, the app sends the level one more time.

#### Heater cooldown

After heating, the panel keeps the pump on for some minutes when you switch the filter pump or spa mode off. The heater thus cools down with water in it. Nobody can stop that.

The app sees a cooldown in one of these ways, but only if a heater was on in the last 15 minutes:

- The panel shows the pump as changing (`***` on the OneTouch, or a light that flashes in the Serial Adapter poll).
- The app sent the command to switch the pump or spa mode off, and the panel still reports it on after 15 seconds.

On a panel with separate equipment for the pool and the spa, the app uses only what the panel reports: the light of that pump flashes in the Serial Adapter poll, or the iAqualink status has the spa off and still gives its water temperature. The training emulator of the manufacturer (RS-2/10 Dual, T.0.1) does both, and stopped the spa pump 5 minutes after the heater. A shared heater (an option switch on the board) is an exception: while its valves turn, that emulator stops both pumps, but reports them as on. The app then shows them as on too.

During a cooldown:

- The status of the pump stays `Running`, because the pump runs.
- `configuration.heater_cooldown` in `GET /api/equipment` and `heater_cooldown` in the `CirculationUpdate` event are `true`.
- The command stays `Queued`, with the reason in `detail`. It becomes `Applied` when the pump or spa mode goes off.
- You can send the command to switch the same equipment off again, for example if the first one was lost. The app sends it through the Serial Adapter, which sets a state, so a repeat does no harm. The response has a new `command_id`.
- Without a Serial Adapter, the app does not send a repeat, because the panel only has a key that toggles, and a second press can cancel the first. The response has the `command_id` of the first command. If you think that the first one was lost, use the OneTouch.

If the panel does not finish in 15 minutes, the command is `Unconfirmed`, and you can send it again.

In a recording of an RS-8 Combo REV T, the filter pump stayed on for 9 min 49 s after the command, and spa mode went off at once. During that time the panel sent no message that names a cooldown. The app thus cannot see a cooldown that starts with a command from another controller, unless the panel shows the pump as changing. The same panel makes the filter pump light flash in the Serial Adapter poll during a cooldown (seen on 2026-12-27). The training emulator of the manufacturer (RS-8 Combo, T.0.1) shows `***` on the OneTouch.

#### What the panel does by itself

The panel also switches equipment without a command. This is normal. `configuration.panel_activity` in `GET /api/equipment` and `panel_activity` in the `CirculationUpdate` event name what is in progress, and the dashboard shows a sentence about it:

| `panel_activity` | Meaning |
|---|---|
| `NoActivity` | Nothing to explain. |
| `HeaterCooldown` | The panel keeps the pump on after heating, so that the heater cools down. |
| `SolarHeatHold` | Somebody switched the pump or spa mode off while only solar heat was on, and the panel keeps the pump on. `heater_cooldown` is also `true`. |
| `TemperatureCheck` | The panel runs the filter pump to measure the water temperature. |

When a pool or spa heater stops, the panel keeps the pump on, because hot water that does not move can damage the heater. In three recordings this took from 5 min 9 s to 5 min 13 s, and the pump then stopped. The app shows it for a maximum of 5 min 30 s, or until the pump stops. If the pump also has another reason to run, it stays on after that. In this case `heater_cooldown` is `false`, because nobody switched anything off. If somebody does, see [Heater cooldown](#heater-cooldown). Solar heat has no cooldown. If somebody switches the pump off during solar heat, the panel can still keep it on. We recorded this one time, until solar heat stopped, and do not know the reason.

Two option switches on the board of the panel can switch the cooldown off: S1 #4 (heater cooldown disabled) and S1 #5 (factory calibration, which removes all delays). They are normally off. The app reads them through the Serial Adapter, and until then it uses the normal position. If one is on, the app does not show a cooldown when a heater stops by itself. We did not test these positions on a real panel.

The sensor measures the water temperature correctly only while water flows. In the first two minutes it can show too hot or too cold a value, because the water stood in the pipe (example: a pipe in the sun). This is normal, and the app shows the values as the panel reports them. If a heater or solar heat is enabled, the panel thus starts the filter pump about once an hour. After some minutes it heats, or it stops the pump again.

The panel sends no message that names a temperature check. The app decides from the time at which the pump starts. A heater must be enabled, the panel must not be in spa mode, Service Mode, or Timeout Mode, and the pump must start at one of these times:

- One hour after it stopped, with a tolerance of one minute.
- Less than two minutes after a heater was enabled, or after Service Mode or Timeout Mode ended.
- At 9:00 on the clock of the panel.

If the app sent the command that started the pump, it is not a temperature check. The app shows a check for a maximum of 4 minutes. If the pump then stays on, it has another reason to run. A pump that starts at another time has no `panel_activity`, so the app does not hide an unusual start.

These times are from an RS-8 Combo REV T in December 2026. Its checks took from 2 min 56 s to 3 min 27 s. Other panels and revisions can use other times, and the app then shows no check. If a person starts the pump on the panel at one of these times, the app shows a check by mistake.

### POST /api/equipment/setpoints

Set the temperature setpoints of the pool, the spa, or the two together. The values are in **Celsius**, from `-10.0` to `50.0`. If a value is out of range, the server returns `400` (`text/plain`).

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

With `--jandy-set-point-editing` (see [configuration.md](configuration.md#change-the-set-points-of-the-panel-menus)), two more fields are available: `freeze_protect`, and `pool_2` for the second set point of a panel with one body of water. `GET` on the same path gives the values that the panel accepts in `possible.freeze_protect` and `possible.pool_2`. A field is `null` there if the app cannot change it now. If the panel does not accept a value, the server returns `400` with `code: "setpoint_not_accepted"`. Send one of these two fields in a request, because the panel shows one page at a time.

If no command dispatcher is available, the server returns `503` (`text/plain` "Command dispatcher not available"). If one of the commands fails, the JSON body has the `status` of each field, and the HTTP code is for the most important failure:

- `409` if the previous setpoint command is still in progress. The body also has `error` and `code: "setpoint_busy"`.
- `503` if no controller is available, or if the app does not yet know the temperature unit of the panel. In the second case, the body also has `error` and `code: "temperature_unit_unknown"`. The app gets the unit from the Serial Adapter, an iAqualink, or a OneTouch, usually less than a minute after it starts.
- `500` for all other failures.

An emulated Serial Adapter can queue commands for different targets, so it sends `pool` and `spa` from one request. An emulated AqualinkTouch accepts one command at a time. If it is the only available controller, a request with the two fields sets `pool` and returns `409` for `spa`. Send `spa` again soon after that.

### POST /api/equipment/chlorinator

Set the output percentage of the chlorinator, the boost mode, or the two together.

The panel has a **separate setpoint for the pool and for the spa**. Use `body` to select one.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/chlorinator \
  -H 'Content-Type: application/json' \
  -d '{ "percentage": 60, "boost": false }'
```

- `percentage` is a number from `0` to `100`.
- `body` is `Pool` (default) or `Spa`, and selects the setpoint for `percentage`. For other values, the server returns `400`.
- `boost` is a boolean. The panel has only one button that changes the boost between on and off. The app thus sends nothing if the boost is already in the requested state. If the state is not known, `false` requires an emulated OneTouch, which reads the state from the panel.

```json
{
  "percentage": { "status": "success", "value": 60, "body": "Pool", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" },
  "boost":      { "status": "success", "value": false, "command_id": "0b6f8f0a-52c3-4c7e-8b0d-2f4f0f7f9a3e" }
}
```

**Note:** There are two types of `503` response. If no dispatcher is available, the body is `text/plain` ("Command dispatcher not available"). If a command fails, the body is JSON with the status of each field.

A `409` tells you that the previous chlorinator command is still in progress. The body also has `error` and `code: "chlorinator_busy"`. Try again soon.

### POST /api/equipment/chemistry/controller

Change the settings of a Jandy ChemLink. Turn on `--jandy-chemlink-editing` first (see [configuration.md](configuration.md#change-the-settings-of-a-chemlink)). Send only the settings that change, with the same field names as `chemistry.controller`:

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/chemistry/controller \
  -H 'Content-Type: application/json' \
  -d '{ "orp": { "setpoint_mv": 700 }, "ph": { "setpoint": 7.6 } }'
```

- `orp` can have `setpoint_mv`, `high_alert_mv`, `low_alert_mv`, `feed_seconds`, `delay_minutes`, `wait_for_ph` and `stop_ph`.
- `ph` can have `setpoint`, `high_alert`, `low_alert`, `feed_seconds` and `delay_minutes`.
- For a feeder that does not stop, send `"feed_continuous": true` and no `feed_seconds`.

`GET` on the same path gives the present `settings`, the `possible` values of each field, and `can_edit`. If one value is not in that list, or a target is not between its low and high alert, the server returns `400` and changes nothing.

The response has a `command_id`. The app opens the menus of the panel, so the change can take some minutes. The command is `Applied` when the panel sends the new settings to the ChemLink. If the app stops in the middle of a request with more than one setting, the panel keeps the settings that are already saved.

### POST /api/equipment/circulation

Set the circulation mode, which selects the body of water that the pump circulates.

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/circulation \
  -H 'Content-Type: application/json' \
  -d '{ "mode": "spa" }'
```

`mode` is `pool`, `spa`, or `spillover`. `pool` turns off spa mode and spillover.

```json
{ "mode": "spa", "status": "success", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" }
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

### Set the level or the colour of a light

`POST /api/equipment/lights/{light_id}` sets one value. `{light_id}` is the `id` of the button. Turn on `--jandy-one-message-lights` first, or `--jandy-laminar-pattern` for laminar jets (see [configuration.md](configuration.md#faster-commands)).

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/lights/<uuid> \
  -H 'Content-Type: application/json' -d '{"brightness_percent": 60}'
curl -X POST http://127.0.0.1:8080/api/equipment/lights/<uuid> \
  -H 'Content-Type: application/json' -d '{"light_pattern": "Light Green"}'
```

A level of 0 switches the dimmer off. The name of the colour must be one of `light_patterns`. To change the colour, the panel switches the light off and on again.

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
{ "body": "spa", "enable": true, "status": "success", "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11" }
```

The codes for failures are the same as for `POST /api/equipment/circulation`. If `body` or `enable` is missing or incorrect, the server returns `400`.

### POST /api/equipment/iaq

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/iaq \
  -H 'Content-Type: application/json' \
  -d '{ "select_button": 3 }'
```

`select_button` is an integer from `0` to `255`. The response is `200 {"select_button":{"status":"success","value":3,"command_id":"..."}}`. The server returns `400` for an incorrect value, `409` if the previous command is still in progress, and `503` if no device is available.

### POST /api/equipment/spa-link

This needs an emulated OneTouch, and a panel revision that permits it (`--jandy-spa-link-editing`). `GET` shows this in `can_edit`.

**`read`** reads the eight buttons and the list of possible functions from the menus of the panel. **`assign`** gives new functions to one or more buttons. Read the buttons first, because the names must be in `functions`:

```bash
curl -X POST http://127.0.0.1:8080/api/equipment/spa-link \
  -H 'Content-Type: application/json' \
  -d '{ "action": "assign", "buttons": [ { "button": 4, "function": "All OFF" } ] }'
```

| Outcome | Status |
|---|---|
| Accepted | `202` |
| Incorrect action, button, or function | `400` |
| The OneTouch does something else | `409` |
| The feature is off, or no emulated OneTouch is available | `503` |

The app then operates the menus, which can take some minutes. To get the progress, use `GET`: `status` is `idle`, `reading`, `writing`, `done`, or `failed`. If the panel has a name more than one time, `functions` has a number for each one ("Swim Jet (2)"), but `function` of a button has the number only after the app changed that button. While a change continues, and after a failure, `requested` has the new function of each button.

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
| Controller busy | `409` (`spaside_controller_busy`) |
| Two or more auxiliaries have this name, so the app cannot tell which one the button would get | `409` (`spaside_function_ambiguous`) |
| No controller can store the assignment | `503` |

**Note:** There are two `503` responses. In developer or replay mode, the body is `{"error":"Spa-side remote control is not available in this mode"}`. If no controller can store an `assign`, the body is `{"error":"No controller can program spa-switch assignments on this system"}`. If `action` is missing or unknown, the server returns `400`.

### GET /api/alerts

Lists the active alerts and the recorded alerts, with the newest first. The app records alerts only with a history database (`--history-db`). Without it, `history_enabled` is `false` and `events` is empty.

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

One event is for the full time of an alert. `state` is `raised`, `cleared`, or `unknown`. `unknown` means that the app stopped while the alert was active, and did not raise it again after the restart. `limit` is from `1` to `200`, and the default is `50`. To read older events, set `before` to the last `raised_ts`.

### GET /api/history/series

List all the series, or get the data of one. If the history is off (no `--history-db`), the server returns `503`.

```bash
# List all the series
curl http://127.0.0.1:8080/api/history/series
```

```json
[
  { "key": "temp/pool", "unit": "C", "label": "", "first_ts": 1700000000, "last_ts": 1700090000, "count": 900, "last_value": 28.1 },
  { "key": "device/4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b90", "unit": "state", "label": "Pool Light", "first_ts": 1700000000, "last_ts": 1700090000, "count": 18, "last_value": 0.0 }
]
```

`label` is the name that the UI shows. The key of a device series is the UUID of its button
(`device/<uuid>`). If you change the name of a device, the series thus stays the same.
A variable-speed pump adds `pump/<uuid>/rpm`, `pump/<uuid>/power` (W), and
`pump/<uuid>/flow` (US gpm), with the label of the pump. All other analog series have an
empty label.

```bash
# Get one series for a period of time
curl 'http://127.0.0.1:8080/api/history/series?key=temp/pool&from=1700000000&to=1700090000&max_points=500'
```

```json
{ "key": "temp/pool", "from": 1700000000, "to": 1700090000, "max_points": 500,
  "points": [ { "ts": 1700000000, "value": 28.1 } ],
  "summary": { "min": 26.4, "max": 29.0, "avg": 27.9 } }
```

For a reading, each point is the average of the samples in its part of the time range. `summary` gives the correct minimum, maximum, and average of the full range. If the range has no samples, there is no `summary`.

For a device (`unit` is `state`), the points are the changes between on (`1`) and off (`0`). `initial` is the state at `from`, or `null` if there is no earlier record. `on_seconds` is the time on in the range. If there are more changes than `max_points`, the server ignores short pauses. This does not change `on_seconds`.

For ranges of more than 30 days, and for samples older than `--history-retention-days`, the server uses the hourly summaries. The smallest interval is then one hour. For a reading, the server moves `from` back to the start of its hour.

The query parameters are:

- `key` — the series. If it is unknown, the server returns `404`.
- `from` — the start time. The default is `0`.
- `to` — the end time. The default is the current time. If it is before `from`, the server returns `400`.
- `max_points` — the maximum number of points, from `1` to `2000`. The default is `500`.

### GET /api/history/export

Downloads the stored samples as CSV, without averages. To get more than one series, repeat `key`. `from` and `to` are the same as above. **Export CSV** on the Trends page uses this route.

```bash
curl -o history.csv 'http://127.0.0.1:8080/api/history/export?key=temp/pool&key=chem/salt_ppm&from=1700000000'
```

```csv
time_utc,series,name,value,unit
2023-11-14 22:13:20,"temp/pool","",28.1,"C"
```

With `resolution=hour`, the export contains the hourly summaries. The app keeps these for more time (`--history-summary-retention-days`). The Trends page uses this for ranges of more than 30 days.

```csv
time_utc,series,name,min,max,avg,count,on_seconds,unit
2023-11-14 22:00:00,"temp/pool","",27.9,28.4,28.1000,14,,"C"
2023-11-14 22:00:00,"device/4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b90","Pool Light",,,,1,1800,"state"
```

`count` is the number of samples, or the number of changes for a device. There is no row for an hour without samples, or for an hour in which a device was off.

The times are in UTC and the temperatures are in °C, for all display preferences. If an export has more than 200,000 rows, the server returns `413` with the code `export_too_large`. Use a shorter range or fewer series.

### GET /api/energy

Returns the current values, all the known devices, and one entry for each local day. `from` and `to` are dates (`YYYY-MM-DD`). The default is the last 30 days. To set the rated watts and the rates, use the `energy` object of `PUT /api/preferences`. For the fields, see the [OpenAPI document](#viewing-the-api-spec).

```bash
curl 'http://127.0.0.1:8080/api/energy?from=2026-12-01&to=2026-12-24'
curl -X PUT http://127.0.0.1:8080/api/preferences -H 'Content-Type: application/json' \
  -d '{"energy": {"currency": "AUD", "default_rate": 0.30, "rated_watts": {"Filter Pump": 1100}}}'
```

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

`type` is one of these values: `ChemistryUpdate`, `StatisticsUpdate`, `TemperatureUpdate`, `CirculationUpdate`, `PumpUpdate`, `HeaterUpdate`, `LightUpdate`, `SystemStatusChange`, `SystemStateUpdate`, `ButtonStateChange`, `AlertTransition`, `CommandOutcome`, or `Unknown`.

### What each endpoint sends

`/ws/equipment` sends:

- `ChemistryUpdate` — pH, ORP, and salt, and the full chlorinator object when its setpoints, output, or health change
- `TemperatureUpdate`
- `CirculationUpdate` — circulation/heater mode changes, the start and end of a [heater cooldown](#heater-cooldown) (`heater_cooldown`), and [what the panel does by itself](#what-the-panel-does-by-itself) (`panel_activity`)
- `PumpUpdate` — the speed, the power, or the flow of a variable-speed pump changed, or the pump stopped reporting
- `HeaterUpdate` — a heater that reports on the bus started or stopped, its faults changed, or it stopped reporting
- `LightUpdate` — the brightness or the pattern of a light changed, or is no longer known
- `ButtonStateChange`
- `SystemStatusChange`
- `AlertTransition` — `{ "condition": ..., "state": "raised" | "cleared", "ts": ..., "detail": ..., "params": <object, optional> }` — `detail` is the English description. `params` has the values (example: `{"salt_ppm": 2400, "threshold_ppm": 2700}`) for translations and automations. The conditions are `chlorinator_fault`, `chlorinator_warning`, `heater_fault` (a heater or heat pump on the RS-485 bus reports a fault; `params.heaters` lists each one as `{ "kind", "id", "faults" }`), `spa_not_warming` (the spa heater is on for 30 minutes and the water does not become warmer), `salt_low`, `service_mode`, `timeout_mode`, `serial_comms_loss`, `device_lost_comms`, and `temperature_stale` (the pump operates, but the water temperature of the active body is older than `--temperature-staleness-threshold`). The app raises `device_lost_comms` when a device does not reply for more than five minutes. `params.devices` lists each such device as `{ "kind", "id" }`. When that list changes, the app sends the alert as `raised` again
- `CommandOutcome` — the final result of an accepted command

`/ws/equipment` sends a `SystemStateUpdate` with the current state when a client connects, and when one of these changes: the pool configuration (during start-up, when the panel gives its model), the mode of the controller (Normal, Service, or Timeout), the freeze protection, or a OneTouch button:

```json
{
  "type": "SystemStateUpdate",
  "payload": {
    "state": "ready",
    "pool_configuration": "PoolOnly",
    "equipment_mode": "Normal",
    "freeze_protection_active": false,
    "onetouch_buttons": [ { "id": 2, "label": "Spa Mode", "is_on": false } ],
    "alerts": []
  }
}
```

`state` is `ready`, `starting`, `service_mode`, or `timeout_mode`. In the last two, the controller accepts no commands. `freeze_protection_active` is `true` while the panel operates equipment to protect it from freezing, and `null` until the panel sends it. `onetouch_buttons` lists the OneTouch buttons as the panel last sent them. The panel sends them seldom, so a state can be old. Both come from the iAqualink pages of the panel. `alerts` lists the active alerts, in the format of `AlertTransition`. If the client has alerts from an earlier connection, replace them with this list.

`/ws/equipment/stats` sends `StatisticsUpdate` frames. Each frame holds all the statistics. A client gets at most one frame in a second.

### Per-type payload fields

These are the fields that the UI uses from each `payload`:

| Event type | Payload fields |
|---|---|
| `TemperatureUpdate` | `pool_temp`, `spa_temp`, `air_temp`, `pool_setpoint`, `spa_setpoint` — each one is an object `{celsius, fahrenheit}`, the same as in `/api/equipment` |
| `ChemistryUpdate` | `ph`, `orp`, `salt_level`; and `chlorinator` — the same object as `chemistry.chlorinator` in REST `/api/equipment` (`generating_percent`, `duty_cycle`, `status`, `health`, `health_flags`, `pool_setpoint_percent`, `spa_setpoint_percent`, `setpoint_percent`, `setpoints_cached`, `generating_reason`). The field is there only when the chlorinator changed. The app examines the state each second, and immediately after a successful `POST /api/equipment/chlorinator`. If it is `null`, the chlorinator is no longer available. A client must thus examine if the field *is there*, and not only its value. `controller` works in the same way: it is there only when the settings of a ChemLink changed |
| `PumpUpdate` | `device_id`, `label`, `rpm`, `power_watts`, `flow_gpm`, `readings_last_updated` (Unix seconds). If the pump stops reporting, all the readings are `null`. This event does not confirm a command. `ButtonStateChange` does that |
| `HeaterUpdate` | `device_id`, `label`, `heater_running`, `heater_cooling`, `heater_faults` (array of fault names). If the heater stops reporting, the three values are `null` |
| `LightUpdate` | `device_id`, `label`, `light_type`, and those of `brightness_percent`, `light_pattern` and `light_patterns` that the light has. A value that is not known is `null` |
| `ButtonStateChange` | `button_id`, `status`, `label` (optional) |
| `SystemStateUpdate` | `state`, `pool_configuration`, `equipment_mode`, `freeze_protection_active`, `onetouch_buttons` |
| `SystemStatusChange` | `status_type`, `source_name`, `source_type` |
| `CommandOutcome` | `command_id`, `description`, `state` (`Applied`, `Unconfirmed` or `Failed`), `detail`, `queued_at`, `sent_at`, `finished_at` — the same object as `GET /api/equipment/commands/{command_id}` |

### Connection limits

- The queue of each connection can hold **100** messages. When it is full, the server removes the oldest message.
- The maximum size of a WebSocket frame from the client is **64 KiB**.
- The HTTP limits also apply to the upgrade request (see [HTTP API conventions](#http-api-conventions)).

### Keepalive and reverse proxies

The server sends a WebSocket ping after approximately **30 seconds** without data. Browsers answer the ping automatically. If a client does not answer, the server closes the connection after 60 seconds.

The ping keeps the connection open when the pool does not change. Without it, a reverse proxy closes a connection that has no data. For example, nginx closes it after 60 seconds.

For the setup of a reverse proxy, see [Use a reverse proxy](panels.md#use-a-reverse-proxy). Set its idle timeout to **60 seconds or more**. With less than approximately 30 seconds, the proxy closes the connection.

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
