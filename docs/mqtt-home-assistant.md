# MQTT and Home Assistant integration

*For pool owners who want to publish pool data, send commands, and use the equipment in Home Assistant. For the list of options with short descriptions, see the [configuration reference](configuration.md).*

This guide tells you how to connect to a broker. It also describes the topics, the commands, and the Home Assistant entities, with examples for mosquitto and Home Assistant.

**Do you use Home Assistant OS or Supervised?** The [Home Assistant add-on](homeassistant-addon.md) finds the broker through the Supervisor and enables discovery by default. You do not need the manual procedure below.

**Do you want dashboards and alerts?** After discovery operates, install the [companion package](homeassistant-companion.md). It has a dashboard, automation blueprints, and helpers.

## Overview

MQTT is **off by default**. To enable it, use `--mqtt`. The app then connects to your broker and publishes:

- the system status, version, and equipment data
- the pool temperatures, chemistry, circulation, and configuration
- the temperature of each body of water, and the state of each pump, heater, chlorinator, auxiliary, and light
- statistics (number of messages, bandwidth, latency, serial health)
- one alert document.

The app also receives commands. You can change setpoints, switch devices, control the chlorinator, and change the circulation mode.

Home Assistant discovery is a separate option (`--home-assistant`), which requires `--mqtt`. The app then publishes one retained message that adds one Home Assistant device with all its entities.

**Note:** You can also set the options in a configuration file. See the [Configuration reference](configuration.md#config-file-format-and-example).

## Connection and CLI options

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--mqtt` | | bool | `false` | Enable the MQTT client. Without this, the other MQTT options have no effect. |
| `--mqtt-host` | | string | `localhost` | Host name or IP address of the broker. |
| `--mqtt-port` | | uint16 | `1883` | Broker port. If you use `--mqtt-tls` and do not set a port, the app uses `8883`. |
| `--mqtt-tls` | | bool | `false` | Enable TLS for the broker connection. |
| `--mqtt-ca-cert` | | string | (none) | CA certificate file that verifies the broker. |
| `--mqtt-client-cert` | | string | (none) | Client certificate for mutual TLS. Requires `--mqtt-client-key`. |
| `--mqtt-client-key` | | string | (none) | Client private key for mutual TLS. Requires `--mqtt-client-cert`. |
| `--mqtt-tls-skip-verify` | | bool | `false` | Do not verify the certificate of the broker. Use this only for tests (see [Security](#security)). |
| `--mqtt-client-id` | | string | auto | MQTT client identifier. If it is empty, the app makes one: `aqualink-<8 hex chars>`. |
| `--mqtt-username` | | string | (none) | Username for broker authentication. |
| `--mqtt-password` | | string | (none) | Password. The app sends it only if you also set a username. |
| `--mqtt-prefix` | | string | `aqualink` | Prefix of all the topics. |
| `--mqtt-status-interval` | | uint32 | `5` | Seconds between publications of the system, pool, and device status. |
| `--mqtt-stats-interval` | | uint32 | `10` | Seconds between publications of the statistics. |
| `--mqtt-on-change` | | bool | `true` | Publish immediately when data changes (after 250 ms), and also at each interval. This includes changes to the chlorinator setpoint, output, and health, which the app examines each second. |
| `--home-assistant` | | bool | `false` | Enable Home Assistant MQTT discovery. Requires `--mqtt`. |
| `--ha-discovery-prefix` | | string | `homeassistant` | Discovery topic prefix of Home Assistant. |
| `--ha-device-id` | | string | derived | Home Assistant device identifier. Requires `--home-assistant`. The default is `aqualink_<slug(prefix)>`. |

### TLS port switch

If you set `--mqtt-tls` and do **not** set `--mqtt-port`, the app uses port `8883`. If you set `--mqtt-port`, the app always uses that port.

```bash
# TLS on, no port set -> connects on 8883
aqualink-automate --mqtt --mqtt-host broker.example.com --mqtt-tls

# TLS on, port set -> connects on 8884
aqualink-automate --mqtt --mqtt-host broker.example.com --mqtt-tls --mqtt-port 8884
```

### Dependency rules

If you break one of these rules, the app does not start:

- Set `--mqtt-client-cert` and `--mqtt-client-key` together, or set neither.
- `--home-assistant` requires `--mqtt`.
- `--ha-device-id` requires `--home-assistant`.

### Auth and password handling

- The app sends the password **only if you also set a username**. If there is no username, the app writes a warning.
- If you set a password without `--mqtt-tls`, the app writes a warning, because it sends the password without encryption.

### Derived identifiers

- If `--mqtt-client-id` is empty, the client id is `aqualink-<8 hex chars>`.
- If `--ha-device-id` is empty, the device id is `aqualink_<slug of the topic prefix>`. With the default prefix, this is `aqualink_aqualink`.

## Security

**Security:** Without `--mqtt-tls`, the username and password go through the network without encryption. If the broker is not on the same machine, enable `--mqtt-tls`.

**Security:** With `--mqtt-tls-skip-verify`, the app does not make sure that the broker is the correct one. A different person can then intercept the connection. Use this option only for tests with a self-signed broker.

With TLS verification (the default when you set `--mqtt-tls`), the client:

- uses TLS 1.2 or later
- uses the certificates of the operating system, and also `--mqtt-ca-cert` if you set it
- makes sure that the certificate is for the correct host name (RFC 6125), and sends SNI.

## Topic scheme

Each topic starts with `<prefix>/`, where `<prefix>` is the value of `--mqtt-prefix`. If the prefix is empty, the topic has no prefix. The examples below use the default prefix `aqualink`.

### State topics (retained)

These topics have the current state. They are **retained**, so a new subscriber gets the last known value immediately.

| Topic | Contents |
| --- | --- |
| `aqualink/system/status` | `{ "online": true, "uptime_seconds": ... }` |
| `aqualink/system/version` | App version and build date. |
| `aqualink/system/equipment` | `model_number`, `firmware_revision`. |
| `aqualink/pool/temperatures` | `air`, `pool`, `spa`, `freeze_protect`, `pool_setpoint`, `pool_setpoint_2`, `spa_setpoint`, `pool_heater_2_enabled`. Each temperature is an object with `celsius` and `fahrenheit`, or null if there is no value. All except `pool_setpoint_2` also have a `last_updated` timestamp and a `stale` flag. The flag can be true only for `air`, `pool`, and `spa`. |
| `aqualink/pool/chemistry` | `orp.value_mv`, `ph.value`, `salt.value_ppm`. |
| `aqualink/pool/circulation` | `mode`, `spa_mode`, `clean_mode`, `pool_configuration`, optional `active_body`, optional `timeout_remaining_seconds`. |
| `aqualink/pool/configuration` | `pool_type`, `system_board`, `equipment_mode`, `date`, `time`. |
| `aqualink/body/{body}/temperature` | One per body of water: `current`, `setpoint`, `is_active`. `{body}` is the name of the body in lowercase letters. |
| `aqualink/device/{slug}` | Full JSON status of one device (see below). |
| `aqualink/ha/{category}_{slug}` | Short state of one device, as one string (see below). *(only when `--home-assistant` is enabled)* |
| `aqualink/status/availability` | `online` or `offline`. Also the Last Will (see below). *(only when `--home-assistant` is enabled)* |
| `aqualink/alert/state` | One alert document, with a boolean for each alert condition. |

### Statistics topics (not retained)

The app publishes the statistics at each `--mqtt-stats-interval`. They are **not retained**, so a new subscriber gets them at the next interval.

| Topic | Contents |
| --- | --- |
| `aqualink/statistics/messages` | Number of messages of each type. |
| `aqualink/statistics/bandwidth` | Total bytes read and written, and average utilisation. |
| `aqualink/statistics/latency` | Latency of the serial read, serial write, and message processing. |
| `aqualink/statistics/serial` | Error rate, overflow, underflow, transmission failures, and depth of the write queue. |

### Availability and Last Will

The app uses the availability topic and the MQTT Last Will only with `--home-assistant`.

The app publishes `online` to `aqualink/status/availability` each time that it connects. If the connection stops without a correct disconnect, the broker publishes `offline`. Home Assistant thus shows the correct availability of the device. The topic is retained.

### Per-device JSON blob and short-string state

Each device has two retained topics. The `{slug}` is the label of the device in lowercase letters, with underscores as a replacement for spaces, hyphens, and dots. For example, `Filter Pump` becomes `filter_pump`.

- `aqualink/device/{slug}` has the **full JSON status** of the device. It also has a `type` field (`aux`, `heater`, `pump`, `chlorinator`, or `light`) and an optional `body_of_water`. Home Assistant entities that use a template read this topic.
- `aqualink/ha/{category}_{slug}` has a **short state as one string**. Simple switch and sensor entities read this topic. The `{category}` (`aux`, `heater`, `pump`, `chlorinator`, `light`) prevents a conflict between two devices that have the same label.

### Worked example: prefix `aqualink`, device `Filter Pump`

These are the topics of a pump that has the label `Filter Pump`:

| Topic | Retained | Carries |
| --- | --- | --- |
| `aqualink/device/filter_pump` | yes | Full JSON status, with `"type": "pump"`. |
| `aqualink/ha/pump_filter_pump` | yes | Short state string (`Running` or `Off`). |
| `aqualink/command/device/filter_pump` | n/a (subscribe) | Receives `ON` or `OFF`. |

To see all the topics:

```bash
mosquitto_sub -h localhost -t 'aqualink/#' -v
```

## Command and response topics

The app subscribes to `aqualink/command/#` (QoS 0). To send a command, publish a message to a topic in the table.

The payload can be JSON or plain text (for example, a number, `ON`, or `OFF`). The app rejects numbers that are out of range.

| Command topic | Payload | Effect |
| --- | --- | --- |
| `aqualink/command/status` | (any) | Publish all the status topics again. |
| `aqualink/command/refresh` | (any) | Update the status, and publish a response. |
| `aqualink/command/device` | JSON `{ "device_id": ..., "action": ... }` | Toggle a device by its UUID or label. This command **always toggles**, and `action` has no effect. To set on or off, use `command/device/{slug}`. |
| `aqualink/command/device/{slug}` | `ON` or `OFF` | Set one device to on or off. |
| `aqualink/command/setpoint` | JSON `{ "target": "pool"\|"spa", "temperature": <celsius> }` | Set the temperature of a body. The value is always in Celsius. |
| `aqualink/command/setpoint/pool` | plain number | Set the pool setpoint. The unit is the `temperature_units` preference (Celsius by default). The Home Assistant number entities use this topic. |
| `aqualink/command/setpoint/spa` | plain number | Set the spa setpoint. The unit is the same as for `setpoint/pool`. |
| `aqualink/command/chlorinator/percentage` | number `0`–`100` | Set the **pool** chlorinator output percentage. |
| `aqualink/command/chlorinator/pool/percentage` | number `0`–`100` | The same as the topic above. |
| `aqualink/command/chlorinator/spa/percentage` | number `0`–`100` | Set the **spa** chlorinator output percentage. |
| `aqualink/command/chlorinator/boost` | `ON` or `OFF` | Enable or disable chlorinator boost. |
| `aqualink/command/circulation/mode` | `pool`, `spa`, or `spillover` | Set the circulation mode. |
| `aqualink/command/heater/{slug}` | `ON` or `OFF` | Enable or disable the thermostat of one heater. The controller selects when the heater operates. |

**Note:** The commands for a device have an effect only after the app discovers the device on the bus.

### Responses

For the `refresh`, `device`, and `setpoint` commands, the app publishes a JSON response to `aqualink/response/{command}`:

```json
{
  "command": "setpoint",
  "status": "success",
  "timestamp": 1718409600,
  "target": "pool",
  "temperature": 28.5
}
```

The `status` field has the result (for example, `success`, `device_not_found`, `no_serial_adapter`, `unknown_equipment_type`, `invalid_value`).

## Home Assistant discovery

With `--home-assistant`, the app publishes one retained discovery message to:

```
<ha-discovery-prefix>/device/<ha-device-id>/config
```

With the default options, this is `homeassistant/device/aqualink_aqualink/config`. This one message adds the device and all its entities. It has these keys:

- `dev` — the device.
- `o` — the origin (this app).
- `availability` — the topic `aqualink/status/availability`, with `online` and `offline`.
- `cmps` — the components. Each component is one entity, and its `p` field is the platform.

### Device object

The `dev` object has these fields:

- `identifiers`: `[<ha-device-id>]`
- `name`: `aqualink-automate`
- `manufacturer`: `Jandy / Zodiac`
- `sw_version`: the project version
- `model` and `hw_version`: the model and firmware of the panel, if the app knows them.

The `unique_id` of each entity is `<ha-device-id>_<suffix>`.

### Static entity types

The app always publishes these entities. If the system does not have a pool or a spa, the app does not publish the entities for it. Until the app detects the configuration, it publishes the entities for the pool and the spa.

| Entity | Platform | Notes |
| --- | --- | --- |
| Pool / Spa / Air / Freeze Protect temperatures | `sensor` | `device_class: temperature`, unit degC. |
| Pool / Spa / Air Temperature Last Updated | `sensor` | `device_class: timestamp`, `entity_category: diagnostic`. The time of the last value (`last_updated`). |
| Pool / Spa / Air Temperature Stale | `binary_sensor` | `device_class: problem`, `entity_category: diagnostic`. On when the value is older than `--temperature-staleness-threshold`. The controller reports temperatures only while the filter pump operates. This entity thus tells you that a value is old. |
| Pool / Spa setpoint | `number` | Follows the `temperature_units` preference: min 15, max 41, step 0.5, °C (default), or min 59, max 106, step 1, °F. Command on `command/setpoint/{pool,spa}`, in the same unit. If you change the preference, Home Assistant gets the new unit and range. The temperature *sensors* always use °C, and Home Assistant converts them. |
| Pool Setpoint 2 | `sensor` | The "TEMP2" maintenance setpoint of the panel (POOLSP2), only on single-body systems. It is read-only, because we did not test changes to POOLSP2 on real hardware. It has a value only when the panel reports one. |
| Pool Heater 2 (TEMP2) | `binary_sensor` | On when the TEMP2 maintenance heating is enabled. Read-only, `payload_on: true` / `payload_off: false`. |
| Spa Mode (switch) | `switch` | Dual-body systems only. On sends `spa` and off sends `pool` to `command/circulation/mode`. |
| ORP | `sensor` | `device_class: voltage`, unit mV. |
| pH | `sensor` | `device_class: ph`. |
| Salt Level | `sensor` | unit ppm. |
| Circulation Mode | `sensor` | From `pool/circulation`. |
| Equipment Mode | `sensor` | From `pool/configuration` (Normal / Service / TimeOut). |
| Spa Mode | `binary_sensor` | `payload_on: true` / `payload_off: false`. |
| Clean Mode | `binary_sensor` | `payload_on: true` / `payload_off: false`. |
| Circulation Mode (select) | `select` | Dual-body systems only. Options `Pool`, `Spa`, `Spillover`. Command on `command/circulation/mode`. |
| Uptime | `sensor` | `device_class: duration`, `entity_category: diagnostic`. |
| Alerts (6) | `binary_sensor` | `device_class: problem`. See below. |

### Alert binary sensors

Six `binary_sensor` entities (`device_class: problem`, `payload_on: true` / `payload_off: false`) read the alert document at `aqualink/alert/state`:

| Key | Display name |
| --- | --- |
| `chlorinator_fault` | Chlorinator Fault |
| `chlorinator_warning` | Chlorinator Warning |
| `salt_low` | Salt Low |
| `service_mode` | Service Mode |
| `serial_comms_loss` | Serial Comms Loss |
| `temperature_stale` | Temperature Stale |

`temperature_stale` is on when the filter pump operates but the water temperature of the active body did not change in the `--temperature-staleness-threshold` time. When the pump is off, no water flows past the sensor, so there is no alert.

### Dynamic device entities

The app also publishes one or more entities for each pool device that it discovers:

| Device kind | Entity | State values |
| --- | --- | --- |
| Pump | `switch` | `state_on: Running`, `state_off: Off`. |
| Auxiliary | `switch` | `state_on: On`, `state_off: Off`. |
| Heater | `sensor` + `switch` | Sensor: `Off` / `Heating` / `Enabled`. Switch "{label} Enable": on when the heater is `Heating` or `Enabled`, command on `command/heater/{slug}`. It enables or disables the thermostat. The controller selects when the heater operates. For example, the spa heater requires the spa mode and the pump. |
| Chlorinator | `switch` + extras | `state_on: On`, `state_off: Off`, plus the entities below. |
| Light | `sensor` + `binary_sensor` | **Read-only.** Sensor: the raw state (`On` / `Off` / `Enabled` / `Pending` / `Unknown`). Binary sensor "{label} On": `ON` when the raw state is `On` or `Enabled`, and `OFF` for all other states. The `sensor` "{label} Colour Mode" shows `light_mode` from the JSON status. |

The switch entities send `ON` and `OFF` to their command topic.

> **Why lights are read-only.** A light in this table is an RS-485 colour-light controller
> (bus ids `0xF0`–`0xF4`), *not* the aux relay that switches the light. The relay is a
> separate `Auxiliary` switch. Use that switch in your automations. The app cannot send a
> command to the light controller, because the controller has no aux id and no label on the
> panel. The light entity gives you the colour mode, which the relay cannot report.
>
> The bus does not tell the app which relay switches which light. To control lights
> directly, a new configuration option would be necessary.

The other chlorinator entities read the JSON status at `aqualink/device/{slug}`:

- `sensor` "Generating %" from `generating_percentage` (unit `%`) is the output **at this moment**. It is `0` when the cell does not operate.
- `sensor` "Target %" from `setpoint_percent` (unit `%`) is the **configured** output for the active body.
- `sensor` "Output State" from `generating_reason` tells you the reason for the output:
    - `Generating`: the cell operates.
    - `Off`: the setpoint is 0%.
    - `PumpOff`: there is a setpoint, but no filter pump operates.
    - `NoFlow`: a pump operates, but the cell reports no water flow.
    - `Fault`: the cell has a warning or an error.
    - `Idle`: there is a setpoint and the cell does not operate, but the app does not know the reason.
    - `Unknown`: there is no data yet.
- `sensor` "Boost Mode" from `boost_mode`.
- `sensor` "Health" from `chlorinator_health`.
- `number` "Pool Output" (0 to 100) shows `pool_setpoint_percent`, command on `command/chlorinator/percentage`.
- `number` "Spa Output" (0 to 100) shows `spa_setpoint_percent`, command on `command/chlorinator/spa/percentage`.
- `switch` "Boost", command on `command/chlorinator/boost`.

> The panel has a **separate** setpoint for the pool and for the spa. If you change one, the other does not change.

> If the output is `0 %` and `Output State` is `PumpOff`, the chlorinator is correct. It operates only while water flows through the cell. In your automations, use `generating_reason`, and not only the percentage.

## Worked setup

This procedure starts with a new broker and ends with the entities in Home Assistant.

### 1. Run a mosquitto broker

If you do not have a broker, use mosquitto with this small configuration:

```ini
# /etc/mosquitto/conf.d/aqualink.conf
listener 1883
allow_anonymous true     # only for local tests; use a login and TLS on a network
```

```bash
mosquitto -c /etc/mosquitto/conf.d/aqualink.conf
```

### 2. Start aqualink-automate with MQTT and Home Assistant

```bash
aqualink-automate \
  --serial-port /dev/ttyUSB0 \
  --mqtt --mqtt-host 192.168.1.100 --mqtt-port 1883 \
  --home-assistant --ha-discovery-prefix homeassistant
```

The same settings in a configuration file:

```ini
# Serial
serial-port = /dev/ttyUSB0

# MQTT
mqtt = true
mqtt-host = 192.168.1.100
mqtt-port = 1883

# Home Assistant
home-assistant = true
ha-discovery-prefix = homeassistant
```

```bash
aqualink-automate --config aqualink.conf
```

The example files [`examples/config-serial.conf`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/examples/config-serial.conf) and [`examples/config-network.conf`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/examples/config-network.conf) also have an MQTT and Home Assistant section that you can copy.

### 3. Enable the Home Assistant MQTT integration

In Home Assistant, add the **MQTT** integration and connect it to the same broker (`192.168.1.100:1883`). If you use the default discovery prefix, the device and its entities show automatically. The name of the device is **aqualink-automate**, and its manufacturer is **Jandy / Zodiac**.

### 4. Verify and control from the command line

See all the topics:

```bash
mosquitto_sub -h 192.168.1.100 -t 'aqualink/#' -v
```

Read the short state of the `Filter Pump`:

```bash
mosquitto_sub -h 192.168.1.100 -t 'aqualink/ha/pump_filter_pump'
```

Set the `Filter Pump` to on:

```bash
# ON or OFF on the command topic of the device
mosquitto_pub -h 192.168.1.100 -t 'aqualink/command/device/filter_pump' -m 'ON'
```

Set the pool setpoint to 28.5 °C. The two commands have the same result:

```bash
# A number on the topic of the pool setpoint
mosquitto_pub -h 192.168.1.100 -t 'aqualink/command/setpoint/pool' -m '28.5'

# JSON on the general setpoint topic
mosquitto_pub -h 192.168.1.100 -t 'aqualink/command/setpoint' -m '{"target":"pool","temperature":28.5}'
```

## Connection behavior

The client uses MQTT 3.1.1 by default. To use MQTT 5.0, set `--mqtt-protocol-version 5.0`. It uses QoS 0, a clean session, and a 60-second keepalive. The CONNACK timeout is 10 seconds.

After a disconnect, the client connects again. It waits longer after each failure (from 5 seconds to 300 seconds). The queue can hold 1000 messages. When it is full, the client removes the oldest message.

For the status of the MQTT connection, use `GET /api/diagnostics/mqtt`. See [Usage and API](usage-and-api.md).

## See also

- [Configuration reference](configuration.md) — all the options.
- [Usage and API](usage-and-api.md) — `GET /api/diagnostics/mqtt` and the HTTP API.
- [INSTALL.md](INSTALL.md) — installation and Docker.
