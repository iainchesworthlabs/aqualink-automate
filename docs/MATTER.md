# Matter (smart-home) support

*For pool owners who pair the equipment with Apple Home, Google Home, Alexa or
SmartThings through Matter. For the options, see the
[Configuration reference](configuration.md). For the Docker network requirement, see
[INSTALL.md](INSTALL.md#matter-bridge-and-host-networking).*

Aqualink Automate makes the pool equipment available to **Apple Home, Google Home, Amazon
Alexa and Samsung SmartThings** through [Matter](https://csa-iot.org/all-solutions/matter/).
You pair the equipment with a QR code.

Matter is implemented as a **sidecar bridge**
([`matter-bridge/`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/matter-bridge/README.md)).
The bridge is a separate Node.js process. It gets the equipment data from the
HTTP/WebSocket API and shows the equipment as a Matter *Aggregator*. The bridge does
**not** link into the C++ app. It uses
[`@matter/main`](https://www.npmjs.com/package/@matter/main) and `ws`, and it needs
Node.js. For the versions, see `matter-bridge/package.json`.

Only the Docker image includes and starts the bridge. In Home Assistant, a separate
add-on operates the bridge (see [Matter in Home Assistant](homeassistant-addon.md#matter)). For other installations, build and
start it yourself.

```
 Apple Home / Google / Alexa / SmartThings
        │  Matter over IPv6 mDNS (UDP 5540 / 5353)
        ▼
 ┌───────────────────────┐   HTTP + WS    ┌──────────────────────────┐
 │  matter-bridge (node)  │ ─────────────▶ │  aqualink-automate (C++)  │
 │  @matter/main Aggregator│  /api/equipment │  RS-485 ⇄ pool hardware   │
 └───────────────────────┘  /ws/equipment   └──────────────────────────┘
```

## MQTT or Matter

MQTT and Matter are two methods to connect the pool to a home app. You do not need the two. Use
**one method for each home app**:

| Your home app | Use |
| --- | --- |
| Home Assistant | MQTT (recommended), or Matter |
| Apple Home, Google Home, Alexa, SmartThings | Matter |
| Home Assistant and one of the other apps | MQTT for Home Assistant, and Matter for the other app |

**Important:** Do not connect the same Home Assistant through MQTT and Matter. It then shows each
device two times. Home Assistant does not combine devices from different integrations, and the app
cannot correct this.

### Select the method

- **Home Assistant add-on:** set `home_assistant_integration` to `mqtt` (the default) or `matter`.
  For `matter`, also install the Matter bridge add-on. See
  [Matter in Home Assistant](homeassistant-addon.md#matter).
- **Docker:** open **Settings → Pool app setup** in the web UI, and select **MQTT**, **Matter**, or the two in the
  **Services** step. Then restart the container. If the options or `MATTER_ENABLED=false` set the
  value, the setup shows it but cannot change it.
- **Other installations:** they do not include the Matter bridge. Use MQTT, or
  [build the bridge](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/matter-bridge/README.md).

If you change Home Assistant from MQTT to Matter, delete the **aqualink-automate** device in
**Settings → Devices & Services → MQTT**. The history stays with the old entities, and the new
entities start without history.

### What Home Assistant shows

| Equipment or data | Through MQTT | Through Matter |
| --- | --- | --- |
| Pumps, auxiliaries, spa mode | Switch | Switch |
| Light relay | Switch, or a light with `--jandy-light-aux-map` | Switch |
| Colour-light controller | State and brightness (read-only) | — |
| Heater | Thermostat, enable switch, state | Thermostat (heat and off) |
| Solar heater | Enable switch, state | Thermostat with the pool setpoint |
| Pool and spa setpoints | Number, and the thermostat | The thermostat |
| Chlorinator output | Number for each body, and a switch | A **light** with a brightness for each body, if you [select it](#optional-sensors) |
| Chlorinator boost | Yes | Switch, if you [select the chlorinator](#optional-sensors) |
| Pool, spa and air temperature | Sensor, with the time of the last value | Sensor |
| pH, ORP, salt level | Sensor | — (Matter has no type for them) |
| Pump speed, power and flow | Sensor | — |
| Estimated power, energy and cost | Sensor | — |
| Circulation mode with spillover | Select | — |
| Freeze protection, service mode, heater cooldown | Sensor | Open/closed sensor, if you [select it](#optional-sensors) |
| Alerts (chlorinator or heater fault, spa not warming, low salt, lost communication) | Sensor | One open/closed sensor for all of them, if you [select it](#optional-sensors) |
| Panel activity | Sensor | — |
| [Companion package](homeassistant-companion.md) (dashboards, automations) | Yes | No, it uses the MQTT entities |
| MQTT broker | Necessary | Not necessary |

Home Assistant shows each dimmable plug as a light. If you select the chlorinator for Matter, its
output is thus a light in Home Assistant, and "turn off all the lights" also stops the
chlorinator. To prevent this, do not put it in an area or a group with lights, and do not expose
it to voice assistants.

The Matter column comes from the device types of the bridge, and from the rules in the
[Matter integration](https://www.home-assistant.io/integrations/matter/) of Home Assistant
(December 2026).

## Cross-controller actuation (why this works on any rig)

A **command dispatcher** sends the commands to the RS-485 bus. Each active controller
tells the dispatcher what it can do (`DeviceActuator`, `SetpointController`,
`ChlorinatorController`, …). The dispatcher then uses the available controller that has the
fastest route for the command (see `command_routes.cpp`). The usual sequence is:

1. **Serial Adapter (RSSA, `0x48`/`0x49`)** — *High*. This is a direct command channel.
2. **AqualinkTouch / iAqualink2 (`0x30–33`)** — *Medium*. To switch a device, it finds the
   `PageButton` that has the name of the device and presses it (`0x11 + index`). For
   setpoints and the chlorinator, it submits a value (select field → `0x80` →
   control-data value). These commands apply immediately.
3. **OneTouch (`0x40–43`)** — *Low*. It uses the menus. To switch a device, it presses
   *Select* on the row of the device on the Equipment ON/OFF page. To change a setpoint, it
   presses the arrow keys on the Set Temperature page. This is slower, because it must
   move through the menus.
4. **PDA (`0x60–63`)** — *Lowest*. It does not support commands yet, and returns
   `NotSupported`.

You can thus control a system that has a Serial Adapter, an AqualinkTouch, or a OneTouch.

## Device mapping

| Aqualink device                         | Matter device type      | Notes                                    |
| --------------------------------------- | ----------------------- | ---------------------------------------- |
| Pump (single/two-speed)                 | On/Off Plug-in Unit     | on/off (VSP speed not a command yet)     |
| Aux / Cleaner / Spillover / Sprinkler   | On/Off Plug-in Unit     | toggle                                   |
| Light relay                             | On/Off Plug-in Unit     | on/off only                              |
| Colour-light controller (`0xF0`–`0xF4`) | (omitted)               | the API refuses its commands, unless `--jandy-light-aux-map` links it to a relay |
| Heater                                  | Thermostat (heat)       | water temperature, setpoint and heat/off for its body; 2–40 °C |
| Chlorinator (SWG)                       | Dimmable Plug-in Unit   | optional, off by default; level = pool output target; off = 0 % |
| Chlorinator, spa output                 | Dimmable Plug-in Unit   | optional, with the chlorinator; pool and spa systems only; level = spa output target |
| Chlorinator boost                       | On/Off Plug-in Unit     | optional, with the chlorinator; starts and stops boost |
| Spa mode                                | On/Off Plug-in Unit     | pool and spa systems only; on = spa, off = pool |
| Pool / Spa / Air temperature            | Temperature Sensor      | read-only; last known value while the pump is off |
| Freeze protection, pool problem, service mode, heater cooldown | Contact Sensor | optional, off by default; see [Optional sensors](#optional-sensors) |
| pH / ORP / salt ppm                     | (omitted)               | Matter has no equivalent type            |

Devices use the names that you set in the web UI. The heat/off control operates only for
heaters with *Pool*, *Spa* or *Solar* in the label. It requires a controller that supports
`POST /api/equipment/heater`.

The panel measures the water only while the pump runs, and the spa only in spa mode. At other times a
thermostat shows the last temperature, not a live one. The bridge keeps it after a restart. Matter
cannot mark it as old, so see the web UI for the time of the last measurement. The bridge and the
panel do not use this value to control a heater. Until the panel sends a first temperature, Apple
Home shows 0°. The separate spa temperature sensor shows only values from the app: after a restart of
the app, it waits for a new measurement.

If the controller refuses a command, the home app shows the real state again. If the app does
not answer, the bridge shows the devices as unreachable. If a device is no longer in the
equipment list, the bridge shows it as unreachable, and removes it after five minutes.

The boost switch shows the output that the cell reports. If the cell is idle (for example,
because the filter pump is off), the switch goes back to off. This occurs also if the panel
accepted the command.

When you set the chlorinator to on, it goes back to its previous output. If the bridge does
not know a previous output, it refuses the command. Set the level as an alternative.

## Optional sensors

By default, a home app gets only the equipment and the temperatures. For all other data, use the web
UI. You can add the sensors below and the chlorinator in **Settings → Smart Home (Matter)**:

| Sensor | Open when |
| --- | --- |
| Freeze Protection | the panel operates equipment to prevent freezing. Only the iAqualink pages of the panel report this. Until then, the bridge does not add the sensor. |
| Pool Problem | the chlorinator or a heater has a fault, the spa does not become warmer, the salt is low, the communication with the panel or with a device stops, or the app pauses its replies to the panel |
| Pool Service Mode | the panel is in Service or Timeout mode and accepts no commands |
| Heater Cooldown | the panel keeps the pump on after you switch it off, to cool the heater |

They are contact sensors, because Apple Home does not show a more specific type, such as a water
freeze detector. The home app thus shows "Open" when the state is active, and "Closed" when it is
not. Apple Home can send a notification when a contact sensor opens.

A change in the settings can take up to one minute. The selection also applies to the separate Matter
bridge add-on, although the card in the web UI shows "Matter disabled" there. If you clear a
selection, the sensor goes away from the home app.

The chlorinator is a control and not a sensor. It adds the output for the pool, the output for the
spa if the system has one, and the boost switch. It is off by default, because a home app can show it
as a light or an outlet. "Turn everything off" in that app then also stops the chlorine production.

pH, ORP and salt are not available, because Matter has no type for them. The set point of the freeze
protection is a setting and not a measured temperature, so the bridge does not send it. The web UI
shows it in the detailed view when the app knows it.

## Enabling / disabling

Matter is **on by default**. The bridge stays on if you do not use `--matter`, or if you
use `--matter` without a value. To disable it, you must set the value to `false`. For all
the Matter options, see the [Configuration reference](configuration.md).

- App: `--matter false` (or `matter = false` in the configuration file).
- Docker: `-e MATTER_ENABLED=false`. The two settings stop the sidecar.
- Web UI: clear **Matter** in the setup, and restart the container.
- Other options: `--matter-storage-path` (default `/data/matter`), `--matter-status-port`
  (default `8099`, localhost only), `--matter-passcode`, `--matter-discriminator`
  (if the passcode or discriminator is `0`, the sidecar makes a random value and stores it).
  The container gives these options to the sidecar, from the command line or the
  configuration file. An option overrides the equivalent `MATTER_*` environment variable.
- API access: if the app requires authentication, set `AQUALINK_API_TOKEN` to the shared
  token, or to an API key that can read and control equipment. If the app does not supply
  plain HTTP on port 80, set `AQUALINK_API_URL`.

## Networking requirement (Docker)

Matter commissioning uses **IPv6 mDNS (UDP 5540 + 5353)**, and the
bridge network of Docker does not send this traffic. The container **must use the host
network**:

```bash
docker run --network host -v aqualink-matter:/data/matter aqualink-automate
# or:
docker compose up      # compose sets network_mode: host and a matter-data volume
```

The volume (`/data/matter`) keeps the pairing data after a restart. The host network is
available only on Linux. On Docker Desktop (macOS or Windows), disable Matter with
`MATTER_ENABLED=false`. For the full Docker procedure, see
[INSTALL.md](INSTALL.md#matter-bridge-and-host-networking).

## Pairing

1. In the web UI, open **Diagnostics → Matter**. When the badge shows **"Ready to pair"**,
   the panel shows a QR code and an 11-digit manual pairing code. At the first start, the
   container log also shows the code. The badge uses the `GET /api/diagnostics/matter`
   route (see [Usage and API](usage-and-api.md#diagnostics)).
2. Add the device in your smart-home app:
   - **Apple Home:** Home app → **+** → *Add Accessory* → scan the QR code. As an
     alternative, select *More options…* and type the manual code. Then accept the
     "uncertified accessory" message. It shows because the bridge uses a test vendor ID.
   - **Home Assistant:** the bridge uses a test certificate, and the Matter Server app refuses it
     by default. In **Matter Server → Configuration**, set **Enable test-net DCL usage** to on,
     and restart that app. Then go to **Settings → Connectivity → Matter → Add device**, and
     scan the QR code. After you pair, set the option to off, because it permits test
     certificates from all new devices. If the equipment is already in Home Assistant through
     MQTT, do not pair Matter there. See [MQTT or Matter](#mqtt-or-matter).
   - **Alexa:** Alexa app → *Devices* → **+** → *Add Device* → *Other* → *Matter* → scan
     the QR code, or type the manual code.
   - **Google Home:** first register the test vendor ID `0xFFF1` and the product ID `0x8000`
     of the bridge in the Google Developer Console (see
     [Pair a Matter device](https://developers.home.google.com/matter/integration/pair)).
     Then: Home app → **+** → *Set up device* → *Matter-enabled device*.
   - **SmartThings:** app → **+** → *Add device* → *Partner devices / Matter* → scan the
     QR code.
3. To add a second smart-home system, share the bridge from the first one. The QR code and the
   manual code operate only for the first pairing. In the first app, open the bridge and select
   its share or pairing-mode function (Home Assistant: *Share device*). Use the new code in the
   second app. Each system has its own fabric, and some systems add more than one. The "Paired
   fabrics" number in the **Matter** panel increases for each fabric.
4. Switch a pool device in the smart-home app, and make sure that the equipment operates.
   Then change a device at the controller, and make sure that the smart-home app shows the
   change.

## Verification status

**Note:** This table shows the results of one test run in the past. The results are not
updated automatically. To get the current status, run the test suites again.

| Check                                                                   | Status |
| ----------------------------------------------------------------------- | ------ |
| C++ unit + integration suites (incl. OneTouch setpoint, dispatcher, fixture replay) | ✅ green (1726 + 101 cases) |
| OneTouch toggle replay driven from `onetouch_equipment_toggle.cap`      | ✅ Navigator emits in-place Select |
| OneTouch setpoint edit model vs `onetouch_setpoint_edit.cap` hardware    | ✅ Select-enter → arrow-step ±1 → Select-commit; Pool=line2/Spa=line3; on-screen units |
| AqualinkTouch (IAQ) aux + setpoint vs `iaq_aux_setpoint.cap` hardware    | ✅ toggle = 0x11+index by name (Pool Light 0x1a, Spillway 0x1c); setpoint = value-submit '1'+value |
| OneTouch chlorinator (% + boost) vs `onetouch_chlorinator.cap` hardware  | ✅ % = Set AquaPure 5% value-steps (Pool=line3); boost start/stop via Boost Pool page |
| Sidecar unit tests, including the Matter endpoints offline               | ✅ run in CI (`matter-bridge` job) |
| Sidecar typecheck + build (matter.js bridge)                            | ✅ `tsc` clean |
| Sidecar boots → emits a valid commissioning QR + manual code            | ✅ verified |
| `/api/diagnostics/matter` (enabled / opt-out / unreachable-sidecar)     | ✅ verified live on a replay fixture |
| Docker `matter-builder` stage builds + prod-pruned sidecar boots        | ✅ verified (node:24-bookworm-slim) |
| Docker runtime stage (NodeSource + tini on ubuntu) + entrypoint         | ✅ verified: both processes supervised, opt-out, SIGTERM, `--version` |
| Full `docker compose up` of the runtime image                           | ⚙️ runs in CI (`docker-verify`) — the in-container C++ build needs a populated `deps/vcpkg`, which the local reuse-vcpkg worktree intentionally omits |
| Physical pairing from Apple Home + a second ecosystem                   | 🔌 manual — requires hardware on the LAN (steps above) |
