# MQTT and Home Assistant integration

*For pool owners who want to publish pool data, send commands, and use the equipment in Home Assistant. For the list of options with short descriptions, see the [configuration reference](configuration.md).*

This guide tells you how to connect to a broker. It also describes the topics, the commands, and the Home Assistant entities, with examples for mosquitto and Home Assistant.

**Do you use Home Assistant OS or Supervised?** The [Home Assistant add-on](homeassistant-addon.md) finds the broker through the Supervisor and enables discovery by default. You do not need the manual procedure below.

**Do you want dashboards and alerts?** After discovery operates, install the [companion package](homeassistant-companion.md). It has a dashboard, automation blueprints, and helpers.

**MQTT or Matter?** Home Assistant can also get the equipment through Matter, without a broker, but with less data. Do not use the two for the same Home Assistant. See [MQTT or Matter](MATTER.md#mqtt-or-matter).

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
| `--mqtt-client-cert` | | string | (none) | Client certificate for mutual TLS (PEM). The file can also have the CA certificates of the chain, after the client certificate. Requires `--mqtt-client-key`. |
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
| `--ha-child-devices` | | bool | `false` | Put the entities into child devices (see [Child devices](#child-devices)). Requires `--home-assistant`. |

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
- `--ha-device-id` requires `--home-assistant`, and can contain only letters, digits, `_` and `-`.
- `--ha-child-devices` requires `--home-assistant`.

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
| `aqualink/system/status` | `{ "online": true, "uptime_seconds": ..., "started_at": ... }`. `started_at` is the start time of the app, in Unix seconds. |
| `aqualink/system/version` | App version and build date. |
| `aqualink/system/equipment` | `model_number`, `firmware_revision`. |
| `aqualink/pool/temperatures` | `air`, `pool`, `spa`, `freeze_protect`, `pool_setpoint`, `pool_setpoint_2`, `spa_setpoint`, `pool_heater_2_enabled`. Each temperature is an object with `celsius` and `fahrenheit`, or null if there is no value. All except `pool_setpoint_2` also have a `last_updated` timestamp and a `stale` flag. The flag can be true only for `air`, `pool`, and `spa`. |
| `aqualink/pool/chemistry` | `orp.value_mv`, `ph.value`, `salt.value_ppm`. Each value is null until there is a reading. `controller` has the settings of a ChemLink, as in `chemistry.controller` of the API, or null. Home Assistant then shows the sensor as unknown. |
| `aqualink/pool/circulation` | `mode`, `spa_mode`, `clean_mode`, `heater_cooldown`, `panel_activity`, `pool_configuration`, optional `active_body`, optional `timeout_remaining_seconds`. |
| `aqualink/pool/configuration` | `pool_type`, `system_board`, `equipment_mode`, `freeze_protection_active` (null until the panel sends it), `date`, `time`, `clock_difference_minutes`. The last three are for the clock of the panel, and are null if the app does not know it. |
| `aqualink/pool/energy` | `power_w`, `total_kwh`, and, with a tariff only, `total_cost` and `currency`. These are estimates. The app publishes them only when a device has [rated watts](usage-and-api.md#energy). Without a history database (`--history-db`), the totals start again from zero when the app restarts, and `last_reset` gives the time of that start. |
| `aqualink/body/{body}/temperature` | One per body of water: `current`, `setpoint`, `is_active`. `{body}` is the name of the body in lowercase letters. |
| `aqualink/device/{slug}` | Full JSON status of one device (see below). |
| `aqualink/ha/{category}_{slug}` | Short state of one device, as one string (see below). *(only when `--home-assistant` is enabled)* |
| `aqualink/status/availability` | `online` or `offline`. The broker keeps this message (retained). It is also the Last Will (see below). *(only when `--home-assistant` is enabled)* |
| `aqualink/status/panel` | `online` while the pool controller sends data, and `offline` at all other times (see below). *(only when `--home-assistant` is enabled)* |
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

The app uses the availability topics and the MQTT Last Will only with `--home-assistant`.

The app publishes `online` to `aqualink/status/availability` each time that it connects. If the connection stops without a correct disconnect, the broker publishes `offline`. Home Assistant thus shows the correct availability of the device. The topic is retained.

`aqualink/status/panel` shows if the pool controller sends data. It is `offline` until the app decodes the first message. It becomes `offline` again if the app decodes no message for `--alert-comms-timeout-seconds`, which also raises the Serial Comms Loss alert. When the data comes back, the topic becomes `online` in approximately 10 seconds.

Home Assistant shows an entity as available only when the two topics are `online`. During a serial failure, the pool entities are thus unavailable, and do not show their old values. Uptime and the alert entities use only `aqualink/status/availability`. They report the condition of the app, so they must stay available during a failure.

### Per-device JSON blob and short-string state

Each device has two retained topics. The `{slug}` is the label of the device in lowercase letters, with underscores as a replacement for spaces, hyphens, and dots. For example, `Filter Pump` becomes `filter_pump`.

- `aqualink/device/{slug}` has the **full JSON status** of the device. It also has a `type` field (`aux`, `heater`, `pump`, `chlorinator`, or `light`) and an optional `body_of_water`. Home Assistant entities that use a template read this topic.
- `aqualink/ha/{category}_{slug}` has a **short state as one string**. Simple switch and sensor entities read this topic. The `{category}` (`aux`, `heater`, `pump`, `chlorinator`, `light`) prevents a conflict between two devices of different types that have the same label.

The panel lets you give the same label to two or more circuits. The circuit with the lowest number keeps the usual `{slug}`, and the app adds the circuit name to the others. For example, if `Aux2` and `Aux3` have the label `Swim Jet`, the slugs are `swim_jet` and `swim_jet_aux3`. In Home Assistant, the second switch has the name `Swim Jet (Aux3)`.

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
| `aqualink/command/light/{slug}` | JSON `{ "brightness_percent": 0`–`100 }` or `{ "light_pattern": <name> }`, or `ON` or `OFF` | Set the level of a dimmer, the colour of a colour light, or the pattern of laminar jets. Requires `--jandy-one-message-lights`, or `--jandy-laminar-pattern` for laminar jets. `ON` and `OFF` are not for laminar jets. The name of the colour or pattern is one of `light_patterns` in `aqualink/device/{slug}`. |
| `aqualink/command/setpoint` | JSON `{ "target": "pool"\|"spa"\|"freeze_protect"\|"pool_2", "temperature": <celsius> }` | Set the temperature of a body, the freeze protection set point or the second pool set point. The value is always in Celsius. The last two require [`--jandy-set-point-editing`](configuration.md#change-the-set-points-of-the-panel-menus). |
| `aqualink/command/setpoint/pool` | plain number | Set the pool setpoint. The unit is the `temperature_units` preference (Celsius by default). The Home Assistant number entities use this topic. |
| `aqualink/command/setpoint/spa` | plain number | Set the spa setpoint. The unit is the same as for `setpoint/pool`. |
| `aqualink/command/chlorinator/percentage` | number `0`–`100` | Set the **pool** chlorinator output percentage. |
| `aqualink/command/chlorinator/pool/percentage` | number `0`–`100` | The same as the topic above. |
| `aqualink/command/chlorinator/spa/percentage` | number `0`–`100` | Set the **spa** chlorinator output percentage. |
| `aqualink/command/chlorinator/boost` | `ON` or `OFF` | Enable or disable chlorinator boost. |
| `aqualink/command/chemistry/controller` | JSON, for example `{ "orp": { "setpoint_mv": 700 } }` | Change the settings of a ChemLink. The fields are the same as in [the API](usage-and-api.md#post-apiequipmentchemistrycontroller). Requires `--jandy-chemlink-editing`. |
| `aqualink/command/circulation/mode` | `pool`, `spa`, or `spillover` | Set the circulation mode. |
| `aqualink/command/heater/{slug}` | `ON` or `OFF` | Enable or disable the thermostat of one heater. The controller selects when the heater operates. |

**Note:** The commands for a device have an effect only after the app discovers the device on the bus.

### Responses

For each command except `status`, the app publishes a JSON response. The topic is `aqualink/response/` and the first part of the command: `refresh`, `device`, `light`, `setpoint`, `heater`, `chlorinator`, or `circulation`. For example, the response to `command/device/{slug}` is on `aqualink/response/device`. The `status` command only publishes the status topics again.

```json
{
  "command": "setpoint",
  "status": "success",
  "timestamp": 1718409600,
  "target": "pool",
  "temperature": 28.5,
  "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11"
}
```

| `status` | Meaning |
| --- | --- |
| `success` | A controller accepted the command. This does not tell you that the panel did it (see below). |
| `busy` | The previous command is still in progress. Try again soon. |
| `device_not_found`, `no_serial_adapter` | No device or controller can do the command. `no_serial_adapter` also occurs while the panel is in service mode or timeout mode, and while the app sends no commands (alert `replies_paused`). |
| `ambiguous_name` | Two or more auxiliaries have the name in the command. Send the id of the device. |
| `unknown_equipment_type`, `invalid_value`, `invalid_target` | The command or its payload is incorrect. |
| `error` | All other failures. |

The response to `refresh` has the status `completed`. If a `device` or `setpoint` command has no value in a necessary field, there is no response, and the app writes to the log. This applies also if the `setpoint` temperature is not above zero.

### Outcome of an accepted command

The app monitors each accepted command. When it knows the result, it publishes one message on `aqualink/response/outcome`. The `command_id` is the same as in the response. This topic has the results of all commands, also from the web UI, the HTTP API, and schedules. The broker does not keep these messages.

```json
{
  "command_id": "7d1f0b0e-4c0e-4d55-9a51-6c1a7f3f0c11",
  "description": "set the pool setpoint to 83",
  "state": "Applied",
  "detail": "",
  "queued_at": 1718409600,
  "sent_at": 1718409602,
  "finished_at": 1718409605
}
```

`state` is `Applied`, `Unconfirmed`, or `Failed`. For the meaning, see [What happened to an accepted command](usage-and-api.md#what-happened-to-an-accepted-command).

## Home Assistant discovery

With `--home-assistant`, the app publishes one retained discovery message to:

```
<ha-discovery-prefix>/device/<ha-device-id>/config
```

With the default options, this is `homeassistant/device/aqualink_aqualink/config`. This one message adds the device and all its entities. It has these keys:

- `dev` — the device.
- `o` — the origin (this app).
- `availability` and `availability_mode: all` — the topics `aqualink/status/availability` and `aqualink/status/panel`, with `online` and `offline`. Uptime and the alerts use a different value (see [Availability and Last Will](#availability-and-last-will)).
- `cmps` — the components. Each component is one entity, and its `p` field is the platform.

The app publishes the payload one time after each broker connection. After that, it publishes the payload only when it changes (for example, when the app finds a device or a name changes).

### Device object

The `dev` object has these fields:

- `identifiers`: `[<ha-device-id>]`
- `name`: `aqualink-automate`
- `manufacturer`: `Jandy / Zodiac`
- `sw_version`: the project version
- `model` and `hw_version`: the model and firmware of the panel, if the app knows them.

The `unique_id` of each entity is `<ha-device-id>_<suffix>`.

### Device ID and reinstalls

Home Assistant identifies the device and its entities by the device ID. If the ID changes, Home Assistant makes a second set of entities. While the first set exists, it adds `_2` to the new entity IDs. To remove the `_2` later, see [Entities with a suffix](homeassistant-companion.md#entities-with-a-suffix). To keep the entity IDs and the history, give the new installation the ID of the old one. Use `--ha-device-id` (`ha_device_id` in the add-on). The ID can contain letters, digits, `_`, and `-`.

At each broker connection, the app looks for the discovery data of other Aqualink Automate devices. For each one, it writes a warning with the device ID to the log.

### Child devices

With `--ha-child-devices`, the payload has a `cdevs` list, and Home Assistant shows these devices below the main one:

- Pool and Spa: temperature, setpoint, thermostat, and the heater of that body.
- One device for each chlorinator, with the name of its label.

The other entities stay on the main device. The unique IDs do not change, so you can enable or disable the option and keep the entities and the history. Each moved entity has a `default_entity_id`. A new installation thus gets the same entity IDs with or without the option.

The option requires Home Assistant 2026.11 or later. An earlier version does not know `cdevs` and rejects the full payload, so the option is off by default.

### Static entity types

If the controller does not report a value, or stops reporting it, the entity shows `unknown`. An example is the temperature of the inactive body on a combo system. On a panel with separate equipment for the pool and the spa, both temperatures show while both pumps operate.

The app always publishes these entities. If the system does not have a pool or a spa, the app does not publish the entities for it. Until the app detects the configuration, it publishes the entities for the pool and the spa.

| Entity | Platform | Notes |
| --- | --- | --- |
| Pool / Spa / Air temperatures | `sensor` | `device_class: temperature`, unit degC. |
| Freeze Protect Temperature | `sensor` | `device_class: temperature`, unit degC, `entity_category: diagnostic`. This is the **set point** of the freeze protection, and not a measured temperature. It has no `state_class`, so Home Assistant keeps no long-term statistics, and other bridges do not show it as a thermometer. |
| Pool / Spa / Air Temperature Last Updated | `sensor` | `device_class: timestamp`, `entity_category: diagnostic`. The time of the last value (`last_updated`). On a new installation, this entity is disabled by default. |
| Pool / Spa / Air Temperature Stale | `binary_sensor` | `device_class: problem`, `entity_category: diagnostic`. On when the value is older than `--temperature-staleness-threshold`. The controller reports temperatures only while the filter pump operates. This entity thus tells you that a value is old. |
| Pool / Spa setpoint | `number` | Follows the `temperature_units` preference: min 15, max 41, step 0.5, °C (default), or min 59, max 106, step 1, °F. Command on `command/setpoint/{pool,spa}`, in the same unit. If you change the preference, Home Assistant gets the new unit and range. The temperature *sensors* always use °C, and Home Assistant converts them. |
| Pool Setpoint 2 | `sensor` | `entity_category: diagnostic`. The "TEMP2" maintenance setpoint of the panel (POOLSP2), only on single-body systems. To change it, use the target `pool_2` of `command/setpoint`. It shows `unknown` until the panel reports a value. |
| Pool Heater 2 (TEMP2) | `binary_sensor` | On when the TEMP2 maintenance heating is enabled. Read-only, `payload_on: true` / `payload_off: false`. |
| Spa Mode (switch) | `switch` | Dual-body systems only. On sends `spa` and off sends `pool` to `command/circulation/mode`. |
| ORP | `sensor` | `device_class: voltage`, unit mV. |
| pH | `sensor` | `device_class: ph`. |
| Salt Level | `sensor` | unit ppm. |
| Circulation Mode | `sensor` | `device_class: enum`. From `pool/circulation`. |
| Heater Cooldown | `binary_sensor` | On while the panel keeps the pump on after heating (`heater_cooldown` in `pool/circulation`). The pump switch shows "on" for that time. |
| Panel Activity | `sensor` | `device_class: enum`. What the panel does by itself: `NoActivity`, `HeaterCooldown`, `SolarHeatHold`, or `TemperatureCheck` (`panel_activity` in `pool/circulation`). An automation can use it to ignore a pump that runs only to measure the water temperature. See [What the panel does by itself](usage-and-api.md#what-the-panel-does-by-itself). |
| Equipment Mode | `sensor` | `device_class: enum`, `entity_category: diagnostic`. From `pool/configuration` (Normal / Service / TimeOut). |
| Freeze Protection | `binary_sensor` | On while the panel operates equipment to protect it from freezing. From `pool/configuration`. It is unknown if the app does not read the iAqualink pages of the panel. |
| Panel Clock Difference | `sensor` | `state_class: measurement`, `entity_category: diagnostic`, unit min. How far the clock of the panel is ahead of the local time of the app. Negative if it is behind, and `unknown` if the app does not know it. |
| Spa Mode | `binary_sensor` | `payload_on: true` / `payload_off: false`. |
| Clean Mode | `binary_sensor` | `payload_on: true` / `payload_off: false`. |
| Circulation Mode (select) | `select` | Only for a pool and a spa that share one set of equipment. Options `Pool`, `Spa`, `Spillover`. Command on `command/circulation/mode`. A panel with separate equipment has a switch for each pump instead. |
| Estimated Power | `sensor` | `device_class: power`, unit W. The three energy sensors are available only after you set the rated watts of a device. They do not need the history (`--history-db`). Without it, the totals start again from zero when the app restarts. Home Assistant sees this as a new meter cycle, and its long-term statistics continue to add up. Their values are [estimates](usage-and-api.md#energy). |
| Estimated Energy | `sensor` | `device_class: energy`, `state_class: total_increasing`, unit kWh. You can add it to the Energy dashboard as an individual device. |
| Estimated Energy Cost | `sensor` | `device_class: monetary`, `state_class: total`, unit = your currency. Available only if you set a tariff (a currency and a rate). Without it, you can calculate the cost in Home Assistant from Estimated Energy. |
| Uptime | `sensor` | `device_class: timestamp`, `entity_category: diagnostic`. The start time of the app (`started_at`). Home Assistant shows it as a relative time. |
| Alerts (13) | `binary_sensor` | `device_class: problem`, `entity_category: diagnostic`. See below. |

### Alert binary sensors

Thirteen `binary_sensor` entities (`device_class: problem`, `entity_category: diagnostic`, `payload_on: true` / `payload_off: false`) read the alert document at `aqualink/alert/state`:

| Key | Display name |
| --- | --- |
| `chlorinator_fault` | Chlorinator Fault |
| `chlorinator_warning` | Chlorinator Warning |
| `heater_fault` | Heater Fault |
| `spa_not_warming` | Spa Not Warming |
| `salt_low` | Salt Low |
| `service_mode` | Service Mode |
| `timeout_mode` | Timeout Mode |
| `serial_comms_loss` | Serial Comms Loss |
| `temperature_stale` | Temperature Stale |
| `device_lost_comms` | Device Not Responding |
| `replies_paused` | Replies Paused |
| `panel_clock_wrong` | Panel Clock Wrong |
| `iaqualink_stuck` | iAqualink Stuck |

`heater_fault` is on when a heater or heat pump that is connected to the RS-485 bus (Jandy LX, LXi, or heat pump) reports a fault for 30 seconds or more. The sensor *{label} Faults* of the heater shows the names of the faults. If the heater stops its reports, the alert stays on until the heater reports that it has no fault. A heater that the panel switches with a relay only cannot report a fault.

`spa_not_warming` is on when the spa heater is on for 30 minutes and the water of the spa does not become warmer. It reads the state of the heater from the panel, so it also operates with a heater on a relay.

`temperature_stale` is on when the filter pump operates but the water temperature of the active body did not change in the `--temperature-staleness-threshold` time. On a panel with separate equipment, the app examines each body with its own pump. When the pump is off, no water flows past the sensor, so there is no alert. The alert starts only if this continues for two minutes, because the first reading arrives some seconds after the pump starts.

The app raises `device_lost_comms` when a device stops replying on the RS-485 bus for more than five minutes, but there is other traffic. This applies to Jandy chlorinators, chemistry controllers, heaters, lights, and ePumps, and to Pentair chlorinators, pumps, and controllers. If there is no traffic on the bus, the app raises only `serial_comms_loss`.

A chlorinator, heater, or chemistry controller can lose power when the filter pump stops. The app thus counts the time only while the filter pump operates. The alert stays on until the device replies.

`replies_paused` is on while the app sends no commands, because its replies possibly reach the panel too late. See [Late replies](hardware-rs485-connectivity.md#late-replies).

`panel_clock_wrong` is on when the clock of the panel and the local time of the app differ by five minutes or more for ten minutes. The usual causes are a daylight saving change that nobody set on the panel, and a clock that slowly loses time. Programs in the panel then start at the wrong time. The alert goes off when the difference is three minutes or less. The app corrects the clock of the panel itself if its conditions for this are true. See `--jandy-correct-panel-clock` in [configuration.md](configuration.md#correct-the-clock-of-the-panel).

`iaqualink_stuck` is on when the panel is not in service mode, but shows the service page to the iAqualink for three minutes or more. This occurred on a REV T panel after a quick change to Service and back to Auto, and continued for more than an hour. The iAqualink app can then show old values. The pool and this app continue to operate. To correct it, set the panel to Service, then to Timeout, and then to Auto, and wait 15 seconds in each mode. **Note:** Service mode switches the equipment off.

The sensor *Panel Clock Difference* shows the difference in minutes at all times. It is negative if the panel is behind. The app gets the time of the panel from an iAqualink or a OneTouch (a real one, or the one that the app emulates).

If the difference is many hours, the time zone of the app is probably wrong. See [Time zone](configuration.md#time-zone).

### Dynamic device entities

The app also publishes one or more entities for each pool device that it discovers:

| Device kind | Entity | State values |
| --- | --- | --- |
| Pump | `switch` | `state_on: Running`, `state_off: Off`. |
| Variable-speed pump | the switch + 3 × `sensor` | "{label} Speed" (rpm), "{label} Power" (W) and "{label} Flow" (gal/min), from `rpm`, `power_watts` and `flow_gpm` in the JSON status at `aqualink/device/{slug}`. Until the pump reports, and again when it stops reporting, the values are null and show as unknown. `readings_last_updated` is the time of the last report, in Unix seconds. |
| Auxiliary | `switch` | `state_on: On`, `state_off: Off`. |
| Heater | `sensor` + `switch` | Sensor: `Off` / `Heating` / `Enabled`. Switch "{label} Enable": on when the heater is `Heating` or `Enabled`, command on `command/heater/{slug}`. It enables or disables the thermostat. The controller selects when the heater operates. For example, the spa heater requires the spa mode and the pump. |
| Heater of one body | `climate` | Has the name Pool or Spa, in addition to the heater entities above. The modes `off` and `heat` send `OFF` and `ON` to `command/heater/{slug}`. The action is `heating` while the heater operates, and `idle` while it is enabled but does not operate. The current temperature and the target come from `pool/temperatures`. A new target goes to `command/setpoint/{pool,spa}`. The unit and the range are the same as for the setpoint `number`. The two bodies share a solar heater, so it has no `climate` entity. |
| Heater that reports on the bus | the above + `binary_sensor` + `sensor` | "{label} Running" from `heater_running`, and "{label} Faults" from `heater_faults` (fault names with commas, or `OK`). A heat pump also has the `binary_sensor` "{label} Cooling" from `heater_cooling`. The values are in the JSON status at `aqualink/device/{slug}`. The app publishes them after the heater reports. If the heater stops reporting, they are unknown. |
| Chlorinator | `switch` + extras | `state_on: On`, `state_off: Off`, plus the entities below. |
| Light | `sensor` + `binary_sensor` or `light` | Sensor: the raw state (`On` / `Off` / `Enabled` / `Pending` / `Unknown`). Binary sensor "{label} On" (read-only): `ON` when the raw state is `On` or `Enabled`, and `OFF` for all other states. If you map a light with `--jandy-light-aux-map`, it gets a `light` entity that you can control, and no binary sensor. The command is on `command/device/{slug}`. The `sensor` "{label} Brightness" (%) shows `brightness_percent` from the JSON status. A laminar pulse controller has the `sensor` "{label} Pattern" (`light_pattern`) in its place. With `--jandy-laminar-pattern`, it also has the `select` "{label} Pattern Selection", with the command on `command/light/{slug}`. |

An auxiliary that is a dimmer keeps its `switch`, and also has the `sensor` "{label} Brightness" (%).

With `--jandy-one-message-lights`, a dimmer and a colour light of a known make also have the `light` entity "{label} Light". It sends its commands to `command/light/{slug}`. For a dimmer, it has a brightness. If you turn it on without a brightness, the app sends the usual `ON` command, and the panel selects the level. For a colour light, the colours of the panel are its effects. The entity shows no effect, because the panel does not report the colour.

The switch entities send `ON` and `OFF` to their command topic.

> **Why lights are read-only by default.** A light here is an RS-485 colour-light controller
> (bus ids `0xF0`–`0xF4`). The panel switches it through the data cable, and the app does not
> send those commands. If an aux relay supplies power to your controller, which the Jandy
> manual tells you not to do, set `--jandy-light-aux-map` (see
> [configuration.md](configuration.md)). The app then sends the commands for the light to
> that relay. A light on a relay, without a controller, is an `Auxiliary` switch.

The other entities of the chlorinator read its JSON status at `aqualink/device/{slug}`. "Output State", "Boost Mode", and "Health" are `enum` sensors. Home Assistant thus shows their values in the automation editor.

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
- `sensor` "Health" from `chlorinator_health`, and "Active Warnings" from `chlorinator_health_flags`. The two are diagnostic.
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
