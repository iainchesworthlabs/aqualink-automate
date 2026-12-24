# Configuration and CLI reference

*For pool owners and operators who use a release of Aqualink Automate. This page is the reference for all command-line flags and configuration-file keys. To build from source, see [INSTALL.md](INSTALL.md).*

Aqualink Automate reads its options at startup, from command-line flags and an optional configuration file. The app does not change this file.

This page has these sections:

- [How options are provided](#how-options-are-provided)
- [Config file format and example](#config-file-format-and-example)
- One section for each option area
- [Non-obvious behaviors and gotchas](#non-obvious-behaviors-and-gotchas)
- [Conflict and dependency matrix](#conflict-and-dependency-matrix)
- [Worked examples](#worked-examples)

## How options are provided

You can set each option on the command line, or as a key in a configuration file. The app uses the two sources together.

### Command line vs config file

- **Command line:** type `--` before the long name of the option (for example, `--mqtt-host 192.168.1.100`). Six options also have a short form: `-c -d -h -v -s -r`.
- **Config file:** select a file with `--config <path>` (or `-c <path>`). The key is the **long name of the option without the dashes** (for example, `mqtt-host`). This applies to all the options on this page.

### Precedence: the command line wins

If you set an option on the command line and in the configuration file, the app uses the value from the command line.

### Flat-INI config format

The configuration file is an INI file without `[sections]`. Each line has one `key = value` pair. For the rules, see [Config file format and example](#config-file-format-and-example).

### Flag truthiness

Some options are *flags*. They have no value on the command line (for example, `--debug`, `--mqtt`, `--disable-https`). In a configuration file, give them a value:

- `true`, `yes`, `on`, or `1` enables the flag. You can use uppercase or lowercase letters.
- **All other values** (for example, `false`, `no`, `0`, or an empty value) have no effect. The flag keeps its default.

All other options must have a value (`mqtt-host = 192.168.1.100`).

### Unknown arguments vs unknown keys

If an option name is not correct, the result is different for each source:

- **Unknown argument on the command line:** the app writes an error in the log and does not start.
- **Unknown key in the configuration file:** the app writes the warning `Config file: unrecognized option '<key>'` and starts. The key has no effect. If a setting does not operate, look for this warning in the log.

**Important:** If you use `--config <path>` and the file does not exist, the app does not start. The `--config` flag is optional.

### Inspecting the live option set

To see all the options of your version, use `GET /api/diagnostics/options`. It returns the long name, short name, and description of each option as JSON.

## Config file format and example

Rules:

- One `key = value` pair per line. The app ignores spaces around the key and the value.
- The app ignores empty lines.
- A line that starts with `#` is a comment.
- If a line has no `=` or no key, the app ignores it and writes a warning.
- For flags, see [Flag truthiness](#flag-truthiness) above.

The repository has four example files. Copy the file that agrees with your wiring, or the file that has all the options:

| File | Use case |
| --- | --- |
| [examples/config-full.conf](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/examples/config-full.conf) | **All options**, with their defaults, as comments. Copy the file and remove the comment marks from the options that you need. |
| [examples/config-serial.conf](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/examples/config-serial.conf) | A physical RS-485 serial port on the host. |
| [examples/config-network.conf](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/examples/config-network.conf) | A remote serial port over a serial-to-Ethernet adapter (RFC2217). |
| [examples/config-docker.conf](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/examples/config-docker.conf) | A Docker container (includes notes about Matter and the host network). |

This is a small example for a physical serial port:

```ini
# config.conf: physical RS-485 on the host
serial-port = /dev/ttyUSB0
baudrate = 9600

jandy-device-type = onetouch
jandy-device-id = 0x41

address = 0.0.0.0       # make the web UI available on all interfaces (see the security note below)
disable-https = true    # use HTTP only
```

Start the app with:

```bash
aqualink-automate --config config.conf
```

## App options

General options.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--config` | `-c` | string | none | Path to the configuration file. If the file does not exist, the app does not start. |
| `--debug` | `-d` | flag | off | Enable debug-level logging. Conflicts with `--trace`. |
| `--trace` | | flag | off | Enable trace-level logging (more verbose than debug). Conflicts with `--debug`. |
| `--help` | `-h` | flag | off | Show the help and exit. |
| `--version` | `-v` | flag | off | Show the version and exit. |
| `--version-detail` | | flag | off | Show detailed version data, including the git commit, and exit. |

`--help`, `--version`, and `--version-detail` operate even if other options on the command line are not correct.

## Serial and connectivity options

These options select how the app connects to the RS-485 bus: a physical port or a network adapter. For the wiring, see [RS-485 connectivity](hardware-rs485-connectivity.md).

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--serial-port` | `-s` | string | platform-specific (see below) | Physical serial port for the Aqualink connection. |
| `--baudrate` | | uint16 | `9600` | No effect. The app always uses 9600 baud. |
| `--remote-serial-port` | `-r` | string | none | Remote serial port as `host:port` (a serial-to-ethernet adapter). |
| `--rfc2217` | | flag | on | Use RFC2217 on the remote port. |
| `--no-rfc2217` | | flag | off | Do not use RFC2217 on the remote port. Use a plain socket. |
| `--rawtcp` | | flag | off | Use raw TCP for the remote port. |

**The default serial port is different on each platform:** `/dev/ttyS0` on Linux and macOS, `COM1` on Windows.

The app uses the physical port unless you set `--remote-serial-port`. For a remote port, RFC2217 is the default. Use `--no-rfc2217` for a plain socket, or `--rawtcp` for raw TCP.

**Note:** The serial line always uses 9600 baud, no parity, 8 data bits, 1 stop bit, and no flow control (9600 8N1).

For the options that you cannot use together, see the [Conflict and dependency matrix](#conflict-and-dependency-matrix).

## Web server and security options

These options are for the HTTP/HTTPS server, which supplies the web UI and the REST/WebSocket API.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--address` | | string | `127.0.0.1` | Network interface to bind to. To use all interfaces, set `0.0.0.0`. |
| `--http-port` | | uint16 | `80` | HTTP port. |
| `--https-port` | | uint16 | `443` | HTTPS port. |
| `--disable-content` | | flag | off | Do not serve the web pages. Enable the APIs only. |
| `--disable-http` | | flag | off | Disable the HTTP server. |
| `--disable-https` | | flag | off | Disable the HTTPS server. |
| `--cert` | | string | exe-relative `ssl/cert.pem` | TLS certificate (PEM). If there is no file at the default path, the app makes a unique self-signed certificate at the first start. |
| `--cert-key` | | string | exe-relative `ssl/key.pem` | Private key of the certificate (PEM). If there is no file at the default path, the app makes one with the permission `0600`. The package does not include a key. |
| `--cachain-cert` | | string | none | CA chain certificate (PEM). |
| `--doc-root` | | string | exe-relative `web` asset dir | Directory that contains the web UI. |
| `--api-auth-token` | | string | none (no auth) | Require a bearer token on all API requests and the WebSocket upgrade. Use a random value with a minimum of 32 characters. If the token has fewer than 16 characters, the app writes a warning at startup. |
| `--api-allowed-origin` | | string (repeatable) | none (check off) | Allowed `Origin` for the API and the WebSocket. If you set it, the app rejects all other origins with HTTP 403. |
| `--api-require-csrf-header` | | flag | off | Require the `X-Requested-With` header on API requests that change state (protection against CSRF). |
| `--insecure-no-auth` | | flag | off | Accept an API without authentication on a non-loopback address. The startup warning then becomes an information message. |

**Security:** By default, the app binds to `127.0.0.1`, and the network cannot connect to it. Set `--address 0.0.0.0` only when you want access from the LAN. Before you do this, enable authentication.

**Some defaults have no fixed value.** The app finds the default `--cert`, `--cert-key`, and `--doc-root` paths from the location of the executable. If you do not set the ports, the app uses 80 and 443.

**API authentication is off by default.** If you set `--api-auth-token`, all API requests and the WebSocket upgrade must have `Authorization: Bearer <token>`. If not, the server returns `HTTP 401`. See [usage-and-api.md](usage-and-api.md).

Set `--cert` and `--cert-key` together, or set neither.

You can use `--disable-https` with the default certificate paths. If you set `--cert` or `--cert-key` yourself, there is a conflict (see the [matrix](#conflict-and-dependency-matrix)).

## Authentication and identity options

These options are for the identity system (users, groups, and entitlements), which is off by default. For the security model, see [SECURITY.md](SECURITY.md). For the design, see [auth-redesign.md](auth-redesign.md).

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--auth-mode` | | enum | `disabled` | Mode of the identity system. `disabled`: there are no users, and the app permits all requests (but `--api-auth-token` applies). `enabled`: each request must have the correct entitlement. Requests without a login get the entitlements of the Guest group, which has none by default. The identity system then replaces the `--api-auth-token` check. |
| `--auth-state-dir` | | string | none (platform secure state dir) | Directory for the authentication data (signing keys, users, groups, API keys, sessions, kiosk). The default is an `auth/` directory in the secure state directory of the platform. Only the owner can read the directory. If the app cannot make a secure directory, it does not start. |
| `--jwt-access-ttl` | | uint32 | `15` | Lifetime of an access token, in minutes. The minimum is 1. |
| `--bootstrap-admin` | | string | none | Username of the first administrator. The app creates it at startup only if `--auth-mode` is `enabled` **and** there are no users. The password comes from `--bootstrap-admin-password-file` or `AQUALINK_BOOTSTRAP_ADMIN_PASSWORD`. |
| `--bootstrap-admin-password-file` | | string | none | File that has the password of the first administrator on its first line. The line must end with a newline. Used only with `--bootstrap-admin`. |

If `--auth-mode` or `--jwt-access-ttl` has an incorrect value, the app does not start.

**Create the first administrator without the setup screen.** Use `--bootstrap-admin <username>` for containers and automatic installations. If a user already exists, this option has no effect.

You cannot type the password on the command line, because other users of the machine can see it in the process table. The app reads the password from these sources, in this sequence:

1. the first line of the `--bootstrap-admin-password-file` file
2. the `AQUALINK_BOOTSTRAP_ADMIN_PASSWORD` environment variable.

The password must have a minimum of 12 characters. If there is no password, the app writes a warning and does not create the administrator.

## MQTT and Home Assistant options

These options publish the pool data to an MQTT broker, with optional Home Assistant discovery. For the topics and entities, see the [MQTT and Home Assistant guide](mqtt-home-assistant.md).

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--mqtt` | | flag | off | Enable the MQTT client. |
| `--mqtt-protocol-version` | | enum | `3.1.1` | MQTT protocol version that the client uses: `3.1.1` or `5.0`. |
| `--mqtt-host` | | string | `localhost` | Host name or IP address of the broker. |
| `--mqtt-port` | | uint16 | `1883` | Broker port. If you use `--mqtt-tls` and do not set a port, the app uses `8883`. |
| `--mqtt-tls` | | flag | off | Enable TLS for the broker connection. |
| `--mqtt-ca-cert` | | string | none | TLS CA certificate path. |
| `--mqtt-client-cert` | | string | none | TLS client certificate path. Requires `--mqtt-client-key`. |
| `--mqtt-client-key` | | string | none | TLS client key path. Requires `--mqtt-client-cert`. |
| `--mqtt-tls-skip-verify` | | flag | off | Do not verify the TLS certificate. |
| `--mqtt-client-id` | | string | none (auto-generated) | MQTT client identifier. |
| `--mqtt-username` | | string | none | Broker username. |
| `--mqtt-password` | | string | none | Broker password. |
| `--mqtt-prefix` | | string | `aqualink` | Base topic prefix for all published topics. |
| `--mqtt-status-interval` | | uint32 | `5` | Status interval between publications, in seconds. |
| `--mqtt-stats-interval` | | uint32 | `10` | Statistics interval between publications, in seconds. |
| `--mqtt-on-change` | | flag | on | Publish immediately when data changes, and also at each interval. |
| `--home-assistant` | | flag | off | Enable Home Assistant MQTT discovery. Requires `--mqtt`. |
| `--ha-discovery-prefix` | | string | `homeassistant` | Home Assistant discovery topic prefix. |
| `--ha-device-id` | | string | none (derived from prefix) | Device identifier for HA discovery. Requires `--home-assistant`. |

**Security:** Without `--mqtt-tls`, the app sends the MQTT username and password without encryption. Use `--mqtt-tls-skip-verify` only for tests, because the app then does not make sure that the broker is the correct one.

## Alerting options

These options are for fault detection and notifications.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--alert-salt-low-ppm` | | uint32 | `2600` | Salt level, in ppm, below which the app raises the salt-low alert. `0` disables the alert. The range is 0–6000. |
| `--alert-webhook-url` | | string | none | The app sends a POST request to this URL each time an alert changes. Use a full `http://` or `https://` URL. |
| `--alert-comms-timeout-seconds` | | uint32 | `60` | Seconds without a decoded message before the app raises the serial-comms-loss alert. The value must be more than 0. |

If one of these values is not correct, the app does not start.

## History options

These options are for the history that the Trends view shows.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--history-db` | | string | none | Path of the SQLite database. If it is empty, the history is off. |
| `--history-retention-days` | | uint32 | `90` | Number of days that the app keeps the samples. It deletes older samples each day. The value must be more than 0. |
| `--history-flush-seconds` | | uint32 | `10` | Interval, in seconds, at which the app writes the samples to disk. The value must be more than 0. |

The history is **off until you set `--history-db`**. Until then, the app records no samples, and the history API returns `503`.

## Equipment options

These options are for the type of pool and the equipment cache.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--pool-configuration` | | enum | `auto` | Installation type. Accepted: `pool-only`, `spa-only`, `combo`, `dual`, `auto`. |
| `--equipment-cache-file` | | string | none | JSON cache of the discovered equipment, so that the dashboard shows immediately after a restart. If it is empty, there is no cache. The cache also keeps the last known chlorinator targets. After a restart, these have the mark "last known" (`setpoints_cached`) until the panel confirms them. |
| `--temperature-staleness-threshold` | | uint | `600` | Age in seconds after which the app marks a temperature as stale. |

The `--pool-configuration` values have these meanings:

| Value | Meaning |
| --- | --- |
| `pool-only` | Single body. |
| `spa-only` | Single body (same model as `pool-only`). |
| `combo` | Dual body, shared equipment. |
| `dual` | Dual body, separate equipment. |
| `auto` | The app detects the type from the bus (the default). |

## Scheduling and preferences options

These options set where the app stores the schedules and the preferences.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--schedules-file` | | string | none | JSON file that stores the schedules. If it is empty, the scheduler is off, and its API routes return `503`. |
| `--preferences-file` | | string | none | JSON file that stores the user and admin preferences. If it is empty, the app keeps the preferences in memory, and they are lost at a restart. |

## Matter options

These options are for the Matter (smart-home) bridge sidecar.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--matter` | | bool | on | Enable the Matter bridge sidecar. To disable it, use `--matter false`. |
| `--matter-storage-path` | | string | `/data/matter` | Directory where the sidecar stores the pairing data. |
| `--matter-status-port` | | uint16 | `8099` | Port of the status and QR server of the sidecar. |
| `--matter-passcode` | | uint32 | `0` | Commissioning passcode (8 digits). If it is `0`, the sidecar makes one and stores it. |
| `--matter-discriminator` | | uint16 | `0` | Commissioning discriminator (0–4095). If it is `0`, the sidecar makes one and stores it. |

**Note:** `--matter` is different from the other flags, because it can have a value:

- Without the flag, or with `--matter` and no value, the bridge is **on**.
- With `--matter false` (or `matter = false` in the file), the bridge is **off**.

The bridge is a separate Node.js process. For the pairing procedure and the Docker network requirement, see [MATTER.md](MATTER.md).

## Jandy emulation options

These options select the Jandy/Zodiac devices that the app emulates on the bus.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--jandy-disable-emulation` | | flag | off | Disable all Jandy controller emulation. |
| `--jandy-disable-presence-gating` | | flag | off | Disable RSSA presence-gating. The app then does not stop its emulated Serial Adapter when there can be a real one on the bus. |
| `--jandy-auto-startup` | | flag | off | Detect the controller from the bus, and select what to emulate (overrides `--jandy-device-type`). |
| `--jandy-device-type` | | enum list | `onetouch iaq serialadapter` | Emulation types, with a space between them: `rs_keypad`, `onetouch`, `iaq`, `pda`, `serialadapter`, `spasideremote`, `unknown`. |
| `--jandy-device-id` | | hex list | per-type (see below) | Hex device IDs (`0xNN`), with a space between them. Use the same sequence as `--jandy-device-type`. |
| `--jandy-nav-password` | | string | `""` | 4-digit password for the Jandy menus that have password protection. |
| `--chlorinator-setpoint-refresh-interval` | | seconds | `300` | Seconds between the times when the app reads the chlorinator Pool/Spa % again from the Set AquaPure menu. `0` disables this, and also the conditions below. OneTouch or IAQ emulation must be active, and the menu must be free. |

The app can read the chlorinator Pool/Spa % only from the Set AquaPure menu page, because the RS-485 protocol has no command for it. If you change the target at the panel or in iAqualink, the app sees the change the next time that it reads the page. The app reads the page at each interval, and also in these conditions:

- The chlorinator is online again after a loss of communication.
- The output that the panel commands is different from the target in the app for several frames, and the app did not change the target itself. The app reads the page one time for each difference, and a maximum of one time each minute.

If you do not set `--jandy-device-type`, the app emulates three devices: **OneTouch** to read the menus, **IAQ** for the status data, and **SerialAdapter** for commands.

If you do not set `--jandy-device-id`, the app uses these IDs:

| Type | Default ID |
| --- | --- |
| `onetouch` | `0x41` |
| `iaq` | `0xA1` |
| `rs_keypad` | `0x09` |
| `pda` | `0x61` |
| `serialadapter` | `0x48` |

If you give more types than IDs, the other types get their default ID from the table.

## Pentair options

There are **no Pentair options**. The app detects the Pentair protocol from the bus automatically.

## Developer and replay options

These options are for diagnostics, and to record and replay bus traffic. For the procedures, see [RECORD_REPLAY.md](RECORD_REPLAY.md).

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--dev-mode` | | flag | off | Enable developer mode. `--replay-filename` requires it. |
| `--replay-filename` | | string | none | Replay file that supplies the test data. |
| `--record-serial` | | string | none | Record the serial port data to a file, so that you can replay it later. A relative path starts from the working directory. `--capture-directory` does **not** apply. |
| `--capture-directory` | | string | `captures` | Directory for the captures that you start from the Diagnostics page or `POST /api/diagnostics/recording`. A relative path starts from the working directory. The app makes the directory at the first recording. |
| `--decode-to-master` | | flag | off | Decode and log the RS-485 frames that go to the master (`0x00`). This only observes the bus. |
| `--replay-frame-period` | | uint32 | `15` | Time between frames in a replay, in milliseconds. `0` = as fast as possible. |
| `--replay-speed` | | double | `1.0` | Speed factor of a replay, applied to `--replay-frame-period` (>1 faster, <1 slower). |
| `--profiler` | | enum | none | Profiling tool: `tracy`, `uprof`, or `vtune`. |
| `--loglevel-<channel>` | | enum | none | Log level of one logging channel (see below). |

Each logging channel has a `--loglevel-<channel>` option. There are 18 channels:

```
certificates  coroutines  developer   devices     equipment  exceptions
main          messages    mqtt        navigation  options     platform
profiling     protocol    scraping    serial      signals     web
```

The levels are `Trace`, `Debug`, `Info`, `Notify`, `Warning`, `Error`, `Fatal`. Example: `--loglevel-protocol Debug`.

> **The audit trail is not a log channel.** The security audit trail is a separate
> system, so there is no `--loglevel-audit`. See
> [Security → Audit trail](SECURITY.md).

### Where on-demand captures are written

The app writes the captures that you start from the web UI or the API only to `--capture-directory`. The file name in `POST /api/diagnostics/recording` must be a `*.cap` name without a path. The app rejects path separators, drive letters, `..`, control characters, and quotes. `GET /api/diagnostics/recording/captures/{filename}` uses the same rules. These endpoints thus cannot read or write other files on the machine.

The default is `captures` in the working directory. If you cannot easily open that directory, select a different one. For example, the [Home Assistant add-on](homeassistant-addon.md) uses its `app_config` folder.

These rules do not apply to `--record-serial`.

### Logging sinks

These options select where the app writes its log. By default (`--log-sinks auto`), the app
selects the destination from its environment. In a terminal or a container, it writes to
the console. With systemd, it also gives each record a priority, so that you can use
`journalctl -u aqualink-automate -p warning`.

| Option | Type | Default | Notes |
|---|---|---|---|
| `--log-sinks` | string | `auto` | `auto`, or a comma-separated list of `console`, `native`, `file`, `journald`. `native` is the log of the operating system (syslog on POSIX, the Event Log on Windows). `file` requires `--log-file`. `journald` is the systemd journal on Linux, and requires libsystemd. If libsystemd is not available, the app uses the console with priority prefixes. `auto` adds the file sink when you set `--log-file`, and uses `journald` with systemd if libsystemd is available. |
| `--log-syslog-facility` | enum | `daemon` | Syslog facility of the `native` sink on POSIX: `daemon`, `user`, `local0`–`local7`. It has no effect on Windows. The audit trail always uses `authpriv`. |
| `--log-format` | enum | `text` | Record format of the **console and file** sinks: `text`, or `json` (one JSON object on each line, for log systems). The native sink always writes only the message. |
| `--log-file-format` | enum | *(follows `--log-format`)* | Record format of the **file** sink only: `text` or `json`. The default is the value of `--log-format`. The `json` format has a timestamp (`ts`) in each record. The `text` format has only a sequence number. |
| `--log-file` | path | *(unset)* | Write the log to this file. This enables the file sink. The app rotates the file when it is full, and also when the app stops. |
| `--log-file-max-size` | bytes | `10485760` (10 MiB) | Maximum size of the log file, in bytes. The app rotates the file before it becomes larger. |
| `--log-file-max-files` | count | `5` | Maximum number of rotated log files to keep. The app deletes the oldest file. |

Examples:

- `--log-sinks console,native --log-syslog-facility local0` writes to the console and to
  syslog.
- `--log-file /var/log/aqualink/app.log --log-format json` writes JSON to the console and
  to a file.
- `--log-file /var/log/aqualink/app.log --log-file-format json` writes text to the console
  and JSON to a file. The `log_to_file` option of the Home Assistant add-on does this.
- `--log-sinks console --log-format json` writes JSON only to the console. Use this with
  the log driver of a container.

**Sinks of the operating system:**

- **Linux:** `journald` writes records with fields, so you can use, for example,
  `journalctl AA_CHANNEL=Web`. The app loads `libsystemd.so.0` when it starts. If the file
  is not there, the app uses the console.
- **macOS:** The native sink is the unified log (`os_log`). To see it, use Console.app or
  `log show`.
- **Windows:** Register the Event Log source one time, with administrator rights and
  `--register-log-source`. To remove it, use `--unregister-log-source`.
  `--install-service` also registers the source. Without this registration, the events
  still show in the Application log, but with a general description.

### Running as a Windows service

On Windows, the app can operate as a service. It then starts at boot, starts again after a
failure, and writes to the Windows Event Log. To install the service, open a prompt with
**administrator rights** and type:

```
aqualink-automate.exe --install-service --config "C:\ProgramData\Aqualink Automate\aqualink-automate.conf"
```

The service uses the `NT AUTHORITY\LocalService` account, which has few rights. The service
keeps all the flags that you give with `--install-service` (`--config`, ports,
`--mqtt-*`, …). If you do not set `--config`, the app uses
`%ProgramData%\Aqualink Automate\aqualink-automate.conf`, and makes the folder and a first
file. Always use **full** paths, because the working directory of a service is `System32`.

To control the service, use the standard tools:

- `Start-Service Aqualink-Automate` and `Stop-Service Aqualink-Automate`
- `Get-Service Aqualink-Automate`
- `sc qc Aqualink-Automate`, which shows the flags of the service.

To remove the service and its Event Log source, use
`aqualink-automate.exe --uninstall-service` with administrator rights.

### Replay requirements

**Important:** `--replay-filename` operates only if you also use *all* of these options:

- `--dev-mode`
- `--profiler <tool>`
- *each* `--loglevel-<channel>` option (all 18).

You cannot use it with `--record-serial`. For a full command, see [Developer replay](#developer-replay).

## Non-obvious behaviors and gotchas

- **The command line overrides the configuration file.** The file cannot change an option that is on the command line.
- **The app does not start if the `--config` file does not exist.** The `--config` flag itself is optional.
- **An unknown key in the configuration file has no effect.** The app only writes a warning. An unknown *command-line* argument stops the startup.
- **`--matter` can have a value.** To disable Matter, use `--matter false`.
- **The two web servers are on by default.** `--disable-http` and `--disable-https` set them to off.
- **An empty value disables some functions.** These are `--history-db`, `--schedules-file`, and `--equipment-cache-file`, and they are empty by default. The history and schedule routes then return `503`.
- **Default values do not cause conflicts.** The checks below apply only to options that you set.

## Conflict and dependency matrix

The app checks two rules at startup. If your options break a rule, the app does not start.

- **Conflict:** you cannot set the two options together.
- **Dependency:** if you set the first option, you must also set the second option.

| Area | Type | Options |
| --- | --- | --- |
| App | conflict | `--debug` ↔ `--trace` |
| Serial | conflict | `--serial-port` ↔ `--remote-serial-port` |
| Serial | conflict | `--rfc2217` ↔ `--rawtcp` |
| Serial | conflict | `--rfc2217` ↔ `--no-rfc2217` |
| Serial | conflict | `--no-rfc2217` ↔ `--rawtcp` |
| Web | conflict | `--disable-http` ↔ `--http-port` |
| Web | conflict | `--disable-https` ↔ `--https-port` |
| Web | conflict | `--disable-https` ↔ `--cert` |
| Web | conflict | `--disable-https` ↔ `--cert-key` |
| Web | conflict | `--disable-https` ↔ `--cachain-cert` |
| Web | dependency | `--cert` requires `--cert-key` (and vice versa) |
| MQTT | dependency | `--mqtt-client-cert` requires `--mqtt-client-key` (and vice versa) |
| MQTT | dependency | `--home-assistant` requires `--mqtt` |
| MQTT | dependency | `--ha-device-id` requires `--home-assistant` |
| Jandy | conflict | `--jandy-disable-emulation` ↔ `--jandy-device-type` |
| Jandy | conflict | `--jandy-disable-emulation` ↔ `--jandy-device-id` |
| Jandy | dependency | `--jandy-device-id` requires `--jandy-device-type` |
| Developer | conflict | `--replay-filename` ↔ `--record-serial` |
| Developer | dependency | `--replay-filename` requires `--dev-mode` |
| Developer | dependency | `--replay-filename` requires `--profiler` |
| Developer | dependency | `--replay-filename` requires every `--loglevel-<channel>` |

## Worked examples

### Remote serial over RFC2217

This example connects through a serial-to-ethernet adapter and emulates a OneTouch device. The web UI is on all interfaces with HTTP:

```bash
aqualink-automate \
  --remote-serial-port 192.168.1.50:8899 \
  --rfc2217 \
  --jandy-device-type onetouch --jandy-device-id 0x41 \
  --address 0.0.0.0 \
  --disable-https
```

The same example as a configuration file:

```ini
remote-serial-port = 192.168.1.50:8899
rfc2217 = true
jandy-device-type = onetouch
jandy-device-id = 0x41
address = 0.0.0.0
disable-https = true
```

```bash
aqualink-automate --config config-network.conf
```

### MQTT with Home Assistant discovery

This example publishes to a broker, and Home Assistant discovers the entities:

```bash
aqualink-automate \
  --serial-port /dev/ttyUSB0 \
  --mqtt --mqtt-host 192.168.1.100 --mqtt-port 1883 \
  --mqtt-username pool --mqtt-password secret \
  --home-assistant --ha-discovery-prefix homeassistant
```

**Security:** Without `--mqtt-tls`, the app sends the username and password without encryption. For the topics and entities, see [mqtt-home-assistant.md](mqtt-home-assistant.md).

### Developer replay

This command has all the necessary options. The UI tests use a similar command:

```bash
aqualink-automate \
  --dev-mode \
  --replay-filename test/fixtures/sample_session.cap \
  --profiler tracy \
  --http-port 18080 --address 127.0.0.1 --disable-https \
  --doc-root assets/web \
  --jandy-disable-emulation \
  --loglevel-certificates info --loglevel-coroutines info \
  --loglevel-developer info --loglevel-devices info \
  --loglevel-equipment info --loglevel-exceptions info \
  --loglevel-main info --loglevel-messages info \
  --loglevel-mqtt info --loglevel-navigation info \
  --loglevel-options info --loglevel-platform info \
  --loglevel-profiling info --loglevel-protocol info \
  --loglevel-scraping info --loglevel-serial info \
  --loglevel-signals info --loglevel-web info
```

To record a file and replay it, see [RECORD_REPLAY.md](RECORD_REPLAY.md).
