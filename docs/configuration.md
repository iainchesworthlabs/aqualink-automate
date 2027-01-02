# Configuration and CLI reference

*For pool owners and operators who use a release of Aqualink Automate. This page is the reference for all command-line flags and configuration-file keys. To build from source, see [INSTALL.md](INSTALL.md).*

Aqualink Automate reads its options at startup, from command-line flags, an optional configuration file, and [the settings that the app saved](#saved-settings). A change applies at the next start.

This page has these sections:

- [How options are provided](#how-options-are-provided)
- [Config file format and example](#config-file-format-and-example)
- One section for each option area
- [Non-obvious behaviors and gotchas](#non-obvious-behaviors-and-gotchas)
- [Conflict and dependency matrix](#conflict-and-dependency-matrix)
- [Worked examples](#worked-examples)

## How options are provided

You can set each option on the command line, or as a key in a configuration file. The app uses these sources together with the saved settings.

### Command line vs config file

- **Command line:** type `--` before the long name of the option (for example, `--mqtt-host 192.168.1.100`). Six options also have a short form: `-c -d -h -v -s -r`.
- **Config file:** select a file with `--config <path>` (or `-c <path>`). The key is the **long name of the option without the dashes** (for example, `mqtt-host`). This applies to all the options on this page.

### Precedence: the command line wins

If you set an option on the command line and in the configuration file, the app uses the value from the command line.

### Saved settings

The app saves some settings itself. It keeps them in a separate file, `--settings-file`, and it never changes your configuration file. The default is `settings.conf` in the state directory. This directory is `/var/lib/aqualink-automate` for the Linux service, `~/.local/state/aqualink-automate` for a Linux or macOS user, and `%LOCALAPPDATA%\aqualink-automate` on Windows.

The command line overrides the saved settings, and the saved settings override the configuration file. Some options are in a group. If a source sets one option of a group, the app ignores that group in the lower sources:

| Group | Options |
| --- | --- |
| Connection | `--serial-port`, `--remote-serial-port`, `--baudrate`, `--rfc2217`, `--no-rfc2217`, `--rawtcp` |
| Emulation | `--jandy-disable-emulation`, `--jandy-device-type`, `--jandy-device-id`, `--jandy-auto-startup` |
| MQTT | `--mqtt`, `--mqtt-host`, `--mqtt-port`, `--mqtt-username`, `--mqtt-password`, `--mqtt-tls`, `--home-assistant` |
| Fast touch panel | `--jandy-fast-touch-panel`, `--jandy-one-message-setpoints`, `--jandy-one-message-switching`, `--jandy-change-notices` |

The app can also save `--matter`, `--history-db`, `--schedules-file`, `--jandy-correct-panel-clock`, and `--jandy-spa-link-editing`. It saves no other options.

In a container, set `--settings-file` to a path on a volume. If you do not, you lose the file when you replace the container. The `docker-compose.yml` file of the project already keeps it on a volume.

The file has the same format as the configuration file, and only its owner can read it. If the file has an incorrect value, the app writes an error to the log and starts without the file.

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
| `--settings-file` | | string | in the state directory | File for the [settings that the app saves](#saved-settings). If it is empty, the app does not save settings. |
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
| `--cert` | | string | exe-relative `ssl/cert.pem` | TLS certificate (PEM). The file can also have the CA certificates of the chain, after the certificate of the server (for example, `fullchain.pem`). The app sends all of them. If there is no file at the default path, the app makes a unique self-signed certificate at the first start. |
| `--cert-key` | | string | exe-relative `ssl/key.pem` | Private key of the certificate (PEM). If there is no file at the default path, the app makes one with the permission `0600`. The package does not include a key. |
| `--cachain-cert` | | string | none | A separate file with the CA certificates of the chain (PEM). The app sends them after the certificate from `--cert`. It is not necessary if the `--cert` file has the full chain. |
| `--doc-root` | | string | exe-relative `web` asset dir | Directory that contains the web UI. |
| `--api-auth-token` | | string | none (no auth) | Require a bearer token on all API requests and the WebSocket upgrade. Use a random value with a minimum of 32 characters. If the token has fewer than 16 characters, the app writes a warning at startup. With `--auth-mode enabled`, the token stops working at the first start without this option. |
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
| `--auth-proxy-trusted-cidr` | | string (repeatable) | none | Address block of a trusted reverse proxy (example: `10.0.0.5/32`). The app uses `X-Forwarded-For` only from these addresses. With `--auth-provider-proxy`, this applies also to the identity headers. A prefix length of 0 is not permitted. |
| `--auth-provider-proxy` | | switch | off | Sign in users from the identity headers of a trusted reverse proxy. Requires `--auth-mode enabled` and a minimum of one `--auth-proxy-trusted-cidr`. |
| `--auth-proxy-header` | | string | `Remote-User` | Header that contains the username. |
| `--auth-proxy-id-header` | | string | none | Header that contains a user ID that does not change. Without it, the username is the ID. If the provider then changes a username, that user gets a new account in the app. |
| `--auth-proxy-groups-header` | | string | `Remote-Groups` | Header that contains the groups of the user at the provider. |
| `--auth-proxy-group-separator` | | character | `,` | Character between the groups in that header. |
| `--auth-proxy-group-map` | | string (repeatable) | none | Gives an app group to the members of a provider group. Write it as `provider-group=App Group`. If there is more than one `=`, the last one divides the two names. A provider group without a map gives no access, also if an app group has the same name. |
| `--auth-proxy-default-group` | | string | none | App group for each user that the proxy signs in. |
| `--auth-provider-oidc` | | switch | off | Sign in users through an OpenID Connect provider. Requires `--auth-mode enabled`, `--oidc-issuer`, `--oidc-client-id` and `--oidc-redirect-uri`. |
| `--oidc-issuer` | | string | none | Issuer URL. It must be the same as in the discovery document of the provider, with the `/` at the end if there is one. It must use `https`. The app accepts `http` only for the same machine. |
| `--oidc-client-id` | | string | none | Client ID that you registered at the provider. |
| `--oidc-client-secret-file` | | string | none | File that has the client secret on its first line. As an alternative, set `AQUALINK_OIDC_CLIENT_SECRET`. Without a secret, the app is a public client and uses only PKCE. |
| `--oidc-redirect-uri` | | string | none | Address to which the provider sends the browser after the login. This is the address of the web UI (example: `https://pool.example.com/`). It must be the same as at the provider. |
| `--oidc-scopes` | | string | `openid profile` | Scopes, with a space between them. `openid` is necessary. |
| `--oidc-username-claim` | | string | `preferred_username` | Claim that contains the username. If there is no such claim, the app uses the email address, and then the user ID. |
| `--oidc-groups-claim` | | string | `groups` | Claim that contains the groups of the user at the provider. |
| `--oidc-group-map` | | string (repeatable) | none | The same as `--auth-proxy-group-map`, for the groups of the OpenID Connect provider. |
| `--oidc-default-group` | | string | none | App group for each user who signs in through the provider. |
| `--oidc-ca-file` | | string | none | PEM file with a private certificate authority for the provider. The app trusts it in addition to those of the system. |

You cannot type the password on the command line, because other users of the machine can see it in the process table. The app reads the password from these sources, in this sequence:

1. the first line of the `--bootstrap-admin-password-file` file
2. the `AQUALINK_BOOTSTRAP_ADMIN_PASSWORD` environment variable.

The password must have a minimum of 12 characters. If there is no password, the app writes a warning and does not create the administrator.

**Sign-in through a reverse proxy.** Put the app behind a proxy that signs users in, such as Authelia or authentik. Then set the address of the proxy and the names of its headers in the app. The proxy must remove these headers from the client requests. It must not be possible for clients to connect from the address of the proxy in a different way. Before you enable this, read [SECURITY.md](SECURITY.md#sign-in-through-a-reverse-proxy). Create the first administrator before the first proxy sign-in, because the app cannot create a proxy account before that.

| Provider | Settings |
| --- | --- |
| Authelia | The defaults (`Remote-User`, `Remote-Groups`, comma). |
| authentik | `--auth-proxy-header X-authentik-username --auth-proxy-id-header X-authentik-uid --auth-proxy-groups-header X-authentik-groups --auth-proxy-group-separator "\|"` |

This example is for the configuration file. Authelia is at `10.0.0.5`, and its group `pool-admins` gets the Administrators group:

```ini
auth-mode=enabled
auth-provider-proxy=true
auth-proxy-trusted-cidr=10.0.0.5/32
auth-proxy-group-map=pool-admins=Administrators
```

**Sign-in through OpenID Connect.** To set it up:

1. Create the first administrator in the app.
2. Register the app at the provider as a web application with the authorization code flow and PKCE (S256). Set the value of `--oidc-redirect-uri` as its only redirect address.
3. Set the options below, and restart the app.
4. Open the web UI at that same address. If you use a different address (for example, an IP address), the app rejects the sign-in.

The app reads the name and the groups of the user from the ID token. If the token does not contain them, the app gets them from the provider. Many providers send groups only if you request them, frequently with `--oidc-scopes "openid profile groups"`.

```ini
auth-mode=enabled
auth-provider-oidc=true
oidc-issuer=https://auth.example.com
oidc-client-id=aqualink
oidc-client-secret-file=/run/secrets/aqualink-oidc
oidc-redirect-uri=https://pool.example.com/
oidc-scopes=openid profile groups
oidc-group-map=pool-admins=Administrators
```

If a sign-in is not successful, the log and the **Sign-in** tab of the Administration view give the reason:

- `certificate verify failed`: the app does not trust the certificate of the provider. Add the authority with `--oidc-ca-file`. On Windows, this can also be necessary for a public authority, because OpenSSL possibly does not find the system certificates (not tested).
- `ID token is not valid`: one possible cause is that the clock of this machine is wrong by more than one minute.

The remaining information applies to the two types of single sign-on. A change to the group map applies to each user at the next sign-in. If a map uses an app group that does not exist, the app writes a warning at startup. The map gives no access until you create the group. The **Sign-in** tab shows the current settings and marks these groups.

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
| `--mqtt-client-cert` | | string | none | TLS client certificate path (PEM). The file can also have the CA certificates of the chain, after the client certificate. Requires `--mqtt-client-key`. |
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
| `--ha-device-id` | | string | none (derived from prefix) | Device identifier for HA discovery: letters, digits, `_` and `-`. Requires `--home-assistant`. |
| `--ha-child-devices` | | flag | off | Group the pool, spa and chlorinator entities into child devices. Needs Home Assistant 2026.11 or later. Requires `--home-assistant`. |

**Security:** Without `--mqtt-tls`, the app sends the MQTT username and password without encryption. Use `--mqtt-tls-skip-verify` only for tests, because the app then does not make sure that the broker is the correct one.

If you set `--mqtt-tls` but not `--mqtt-port`, the app uses port 8883 as an alternative to 1883.

Use `--mqtt-client-cert` and `--mqtt-client-key` together. `--home-assistant` requires `--mqtt`. `--ha-device-id` and `--ha-child-devices` require `--home-assistant`.

## Alerting options

These options are for fault detection and notifications.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--alert-salt-low-ppm` | | uint32 | `2600` | Salt level, in ppm, below which the app raises the salt-low alert. `0` disables the alert. The range is 0–6000. |
| `--alert-webhook-url` | | string | none | The app sends a POST request to this URL each time an alert changes. Use a full `http://` or `https://` URL. If the connection fails, the app tries one more time. If the answer is not 2xx, the app writes a warning and does not try again. |
| `--alert-webhook-format` | | string | `json` | `json` sends the alert as a JSON document. `ntfy` sends it as a phone notification to an [ntfy](https://ntfy.sh/) topic. |
| `--alert-webhook-authorization` | | string | none | Value of the `Authorization` header for the webhook (example: `Bearer <token>`). This is a secret. Put it in the configuration file, and not on the command line. |
| `--alert-webhook-repeat-hours` | | uint32 | `24` | Hours between webhook reminders while an alert stays active. With `0`, the app sends each alert one time. The range is 0–720. |
| `--alert-comms-timeout-seconds` | | uint32 | `60` | Seconds without a decoded message before the app raises the serial-comms-loss alert. The value must be more than 0. |

If one of these values is not correct, the app does not start. The webhook authorization can contain only printable ASCII characters.

These options set the initial values. You can change them in **Settings → System Preferences** while the app operates. The values in the preferences file then override the options.

### Alerts on a phone

[ntfy](https://ntfy.sh/) sends notifications to its Android and iOS apps. You can use the public server or your own server.

1. Install the ntfy app and subscribe to a topic. On the public server, all persons who know the topic name can read it, so use a name that is difficult to guess.
2. In **Settings → System Preferences**, set the webhook URL to the topic (for example `https://ntfy.sh/your-topic`) and the format to **ntfy**.
3. If the topic requires a login, type `Bearer <access token>` as the webhook authorization.
4. Select **Save and send test**. The page shows if the server accepted the notification.

A new alert has high priority, and a cleared alert has default priority. The text is in English. While an alert stays active, the app sends it again at the interval of `--alert-webhook-repeat-hours`. In the JSON format, such a reminder has `"reminder": true`.

If you change the webhook URL to a different server, the app removes the stored authorization. It thus does not send the secret to the wrong server.

## History options

These options are for the history that the Trends view shows.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--history-db` | | string | none | Path of the SQLite database. If it is empty, the history is off. |
| `--history-retention-days` | | uint32 | `90` | Number of days that the app keeps individual samples and cleared alerts. It deletes older data at startup and then each day. The value must be more than 0. |
| `--history-summary-retention-days` | | uint32 | `1826` | Number of days that the app keeps hourly summaries (the default is five years). The app never deletes a summary before its samples. The value must be more than 0. |
| `--history-flush-seconds` | | uint32 | `10` | Interval, in seconds, at which the app writes the samples to disk. The value must be more than 0. |

The history is **off until you set `--history-db`**. Until then, the app records no samples, and the history API returns `503`. The app still raises alerts, but can list only the active ones. The same database contains the daily [energy totals](usage-and-api.md#energy). The app does not delete those totals. Without a history database, the app keeps them only until it restarts.

The app also stores a summary of each full hour. For a reading, this is the minimum, the maximum, the average, and the number of samples. For a device, it is the time on. Summaries are small, so the app keeps them for years. The Trends page uses them for ranges of more than 30 days, and when the samples are no longer available. After an upgrade, the first start makes summaries of the samples that are already in the database.

The app counts a device as on until it records the next change. The time on thus includes the time when the app was stopped while the device was on.

If the app decodes no messages from the bus, it records no readings. A serial failure thus shows as a gap.

## Equipment options

These options are for the type of pool and the equipment cache.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--pool-configuration` | | enum | `auto` | Installation type. Accepted: `pool-only`, `spa-only`, `combo`, `dual`, `auto`. |
| `--equipment-cache-file` | | string | none | JSON cache of the discovered equipment, so that the dashboard shows immediately after a restart. If it is empty, there is no cache. The cache also keeps the last known chlorinator targets. After a restart, these have the mark "last known" (`setpoints_cached`) until the panel confirms them. It does the same for the settings of a ChemLink. |
| `--temperature-staleness-threshold` | | uint | `600` | Age in seconds after which the app marks a temperature as stale. |

The `--pool-configuration` values have these meanings:

| Value | Meaning |
| --- | --- |
| `pool-only` | Single body. |
| `spa-only` | Single body (same model as `pool-only`). |
| `combo` | Dual body, shared equipment. |
| `dual` | Dual body, separate equipment: the pool and the spa each have a filter pump, and both can operate at the same time (Jandy "Dual" models, such as RS-2/6 and RS-2/10). |
| `auto` | The app detects the type from the bus (the default). |

## Scheduling and preferences options

These options set where the app stores the schedules and the preferences.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--schedules-file` | | string | none | JSON file that stores the schedules and the marks of filtration runs. If it is empty, the scheduler is off, and its API routes return `503`. |
| `--preferences-file` | | string | none | JSON file that stores the user and admin preferences. If it is empty, the app keeps the preferences in memory, and they are lost at a restart. This includes the location for sunrise and sunset schedules. The app keeps the list of [kiosks and wall panels](panels.md#find-lock-or-remove-a-panel) in `wall-panels.json` in the same folder. |

If the scheduler cannot read a schedule (for example, from a newer version), it keeps the schedule in the file without changes.

The `.deb`, `.rpm`, and tarball installations set the two files and the equipment cache in `/etc/aqualink-automate/aqualink-automate.conf`. If you changed that configuration file, an upgrade does not change it. Add the settings yourself.

If the app cannot read one of the files at startup, it starts without that data. Before it writes the file again, it copies the damaged file to `<file>.damaged`. A new damaged file replaces an earlier copy. To get the data back:

1. Repair the copy.
2. Stop the app.
3. Give the copy the original name.

## Backup and restore options

These commands save or replace the state files of the app, and then stop. The app does not start.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--backup-to` | | string | none | Write a backup to this file. |
| `--backup-history-to` | | string | none | Write a copy of the history database to this file. |
| `--restore-from` | | string | none | Restore a backup from this file. |
| `--restore-history-from` | | string | none | Replace the history database with this copy. |
| `--backup-passphrase-file` | | string | none | File that has the passphrase of the backup on its first line. As an alternative, set the `AQUALINK_BACKUP_PASSPHRASE` environment variable. For a new backup, the minimum is 12 characters. |
| `--restore-schedules-enabled` | | flag | off | Keep restored schedules enabled if they were enabled in the backup. |

Use these commands with the same `--config` file (or the same options) that the app usually has. Those options select the state files.

**Contents of a backup**

| State | Without a passphrase | With a passphrase |
| --- | --- | --- |
| Schedules, equipment cache, groups, preferences of each user | Yes | Yes |
| Preferences | Yes, without the alert webhook URL | Yes |
| Saved settings | Yes, without the MQTT password | Yes |
| Configuration file | Settings only: no comments, passwords or tokens | Complete |
| Users, API keys, kiosk PIN | No | Yes |

A backup never contains history (use `--backup-history-to`), sessions, signing keys, TLS keys, the audit log, serial captures, or Matter pairing data. To keep the Matter pairing, stop the app and copy the `--matter-storage-path` folder. In the container image, this is the volume at `/data/matter`.

**Results of a restore**

The app first examines the full backup. If there is an error, it changes nothing. It copies the old files to a `before-restore-<time>` folder near the state files. That folder can contain secrets, so delete it when it is not necessary.

- The restored schedules are off, because they operate equipment. Examine them, and then enable them on the Schedules page. For the same reason, the app does not restore the marks of filtration runs, unless you use `--restore-schedules-enabled`.
- The app does not change the current configuration file. It saves the one from the backup as `restored-configuration.conf` near the state files.
- If the backup contains users, all users must sign in again.
- If this installation has no file for some of the data, the command does not restore that data, and tells you.

You can make a backup while the app operates. **Before a restore, stop the app.** If you do not, the app overwrites the restored files.

For a Linux package installation, run the commands as the service user and with its state directory. The commands then find the authentication files, and the service can read the restored files:

```bash
sudo -u aqualink env STATE_DIRECTORY=/var/lib/aqualink-automate aqualink-automate \
  --config /etc/aqualink-automate/aqualink-automate.conf \
  --backup-to /var/lib/aqualink-automate/backup.json \
  --backup-passphrase-file /path/to/passphrase

sudo systemctl stop aqualink-automate
sudo -u aqualink env STATE_DIRECTORY=/var/lib/aqualink-automate aqualink-automate \
  --config /etc/aqualink-automate/aqualink-automate.conf \
  --restore-from /var/lib/aqualink-automate/backup.json \
  --backup-passphrase-file /path/to/passphrase
sudo systemctl start aqualink-automate
```

With `--auth-mode enabled`, an administrator can also make and restore backups in the web UI. See [Usage and API](usage-and-api.md#backup-and-restore).

The Home Assistant add-on keeps its data in `/data`. If a Home Assistant backup includes the add-on, it already contains this data.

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
- You can also select it in the setup of the web UI. See [MQTT or Matter](MATTER.md#mqtt-or-matter).

The bridge is a separate Node.js process. The Docker image includes it, starts it, and gives it these options. Other installations do not include it. For the pairing procedure and the Docker network requirement, see [MATTER.md](MATTER.md).

## Jandy emulation options

These options select the Jandy/Zodiac devices that the app emulates on the bus.

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--jandy-disable-emulation` | | flag | off | Disable all Jandy controller emulation. The app then only listens: it sends nothing to the panel, and cannot operate the equipment. |
| `--jandy-fast-touch-panel` | | `auto`, `on`, `off` | `auto` | Emulate one more AqualinkTouch at a free `0x30` to `0x32` address. With `auto`, it stays off beside a real iAqualink if the panel is older than REV T. See [Faster commands](#faster-commands). |
| `--jandy-one-message-setpoints` | | `auto`, `on`, `off` | `auto` | Send pool and spa temperature set points in one message. Requires `--jandy-fast-touch-panel`. |
| `--jandy-one-message-switching` | | `auto`, `on`, `off` | `auto` | Send on/off commands in one message when the Serial Adapter cannot. Requires `--jandy-fast-touch-panel`. |
| `--jandy-change-notices` | | `auto`, `on`, `off` | `auto` | Ask the panel to report each change of the equipment. Requires `--jandy-fast-touch-panel`. |
| `--jandy-one-message-lights` | | `auto`, `on`, `off` | `off` | Set the level of a dimmer and the colour of a colour light. Tested only on an emulator, so it is off by default. Requires `--jandy-fast-touch-panel`. See [Faster commands](#faster-commands). |
| `--jandy-correct-panel-clock` | | `auto`, `on`, `off` | `auto` | Set the clock of the panel to the local time when it is wrong. See [Correct the clock of the panel](#correct-the-clock-of-the-panel). |
| `--jandy-spa-link-editing` | | `auto`, `on`, `off` | `auto` | Change what the buttons of a Spa Link do. See [Change the Spa Link buttons](#change-the-spa-link-buttons). |
| `--jandy-disable-presence-gating` | | flag | off | Disable presence-gating. The app then does not stop its emulated Serial Adapter or iAqualink when there can be a real one on the bus. |
| `--jandy-allow-network-queries` | | flag | off | On a network serial link, send the routine Serial Adapter queries also when an iAqualink reports the same values. See [Late replies](hardware-rs485-connectivity.md#late-replies). |
| `--jandy-laminar-pattern` | | `auto`, `on`, `off` | `off` | Select the pattern of the laminar jets in the menus of the panel. Tested only on an emulator, so it is off by default. See [Select the pattern of the laminar jets](#select-the-pattern-of-the-laminar-jets). |
| `--jandy-chemlink-editing` | | `auto`, `on`, `off` | `off` | Let a person change the settings of a ChemLink. They control the chemical feeders. Tested only on an emulator, so it is off by default. See [Change the settings of a ChemLink](#change-the-settings-of-a-chemlink). |
| `--jandy-set-point-editing` | | `auto`, `on`, `off` | `off` | Let a person change the freeze protection set point and the second pool set point. Tested only on an emulator, so it is off by default. See [Change the set points of the panel menus](#change-the-set-points-of-the-panel-menus). |
| `--jandy-auto-startup` | | flag | off | Detect the controller from the bus, and select what to emulate (overrides `--jandy-device-type`). |
| `--jandy-device-type` | | enum list | `onetouch iaq serialadapter` | Emulation types, with a space between them: `rs_keypad`, `onetouch`, `iaq`, `pda`, `serialadapter`, `spasideremote`, `unknown`. |
| `--jandy-device-id` | | hex list | per-type (see below) | Hex device IDs (`0xNN`), with a space between them. Use the same sequence as `--jandy-device-type`. |
| `--jandy-nav-password` | | string | `""` | 4-digit password for the Jandy menus that have password protection. |
| `--chlorinator-setpoint-refresh-interval` | | seconds | `300` | Seconds between the times when the app reads the chlorinator Pool/Spa % again from the Set AquaPure menu. `0` disables this, and also the conditions below. OneTouch or IAQ emulation must be active, and the menu must be free. |
| `--jandy-light-aux-map` | | pair list | none | `<light id>=<aux>` pairs, with a space between them (example: `0xf0=Aux3 0xf1=AuxB1`). Each pair gives the aux relay that supplies power to a colour-light controller. Do not set it for an installation that follows the Jandy manual. If a light has no pair, the app can only read it. See below. |

The app can read the chlorinator Pool/Spa % only from the Set AquaPure menu page, because the RS-485 protocol has no command for it. If you change the target at the panel or in iAqualink, the app sees the change the next time that it reads the page. The app reads the page at each interval, and also in these conditions:

- The chlorinator is online again after a loss of communication.
- The output that the panel commands is different from the target in the app for several frames, and the app did not change the target itself. The app reads the page one time for each difference, and a maximum of one time each minute.

The controller shows the Set AquaPure page only while it can see the chlorinator. If the page is not in the menu, for example because the chlorinator has no power, the app does not try again until the chlorinator is online.

If you do not set `--jandy-device-type`, the app emulates three devices: **OneTouch** to read the menus, **IAQ** for the status data, and **SerialAdapter** for commands.

If there is a real iAqualink on the bus, the app finds it and stops its emulated IAQ. OneTouch and SerialAdapter continue. If you remove the real iAqualink, start the app again to use the emulated IAQ.

If you do not set `--jandy-device-id`, the app uses these IDs:

| Type | Default ID |
| --- | --- |
| `onetouch` | `0x41` |
| `iaq` | `0xA1` |
| `rs_keypad` | `0x09` |
| `pda` | `0x61` |
| `serialadapter` | `0x48` |

If you give more types than IDs, the other types get their default ID from the table.

A Jandy Infinite WaterColors controller (ids `0xF0`–`0xF4`) reports the on/off state and the brightness of its lights. The Jandy manual says to connect it directly to a breaker and not to a relay. The panel then switches the lights through the data cable, and the app can only read them. Do not set `--jandy-light-aux-map` for such an installation.

If an aux relay supplies power to your controller, set `--jandy-light-aux-map`. No message tells the app which relay that is. After the app finds the relay, it sends the commands for the light to that relay. The state of the light still comes from its controller. The app does not accept an ID outside `0xF0`–`0xF4`, a name that is not an aux relay, or two entries for one light. The brightness is read-only.

### Features and the revision of the panel

Not all panels have the same functions. The app reads the revision of the panel (for example `REV T`) and compares it with the first revision that has each feature. A later revision also has the feature: `T` is after `MMM`, and `T.2` is after `T`.

| Feature | Option | First revision |
| --- | --- | --- |
| Fast touch panel | `--jandy-fast-touch-panel` | Q |
| One-message set points | `--jandy-one-message-setpoints` | T |
| One-message on/off commands | `--jandy-one-message-switching` | T |
| Change notices | `--jandy-change-notices` | T |
| Light levels and colours | `--jandy-one-message-lights` | T (emulator only) |
| Clock correction | `--jandy-correct-panel-clock` | I |
| Spa Link button changes | `--jandy-spa-link-editing` | I |
| Laminar patterns | `--jandy-laminar-pattern` | T (emulator only) |
| ChemLink changes | `--jandy-chemlink-editing` | T (emulator only) |
| Panel set point changes | `--jandy-set-point-editing` | T (emulator only) |

Each option has three values:

- `auto` (the default, except for the light levels, the colours, the laminar patterns, the ChemLink changes and the panel set point changes): the feature is on if the revision of the panel has it. It stays off until the app has read the revision. Beside a [real iAqualink](#faster-commands-and-a-real-iaqualink), the one-message commands and the change notices also stay off, and the fast touch panel needs REV T.
- `on`, or the option without a value: the feature is on, also if the revision is too old or there is a real iAqualink. The panel can then ignore the commands or do something different, and the real iAqualink can go offline.
- `off`: the feature is always off.

The card **Panel features** on the Settings page shows the revision of your panel, and for each feature the first revision, the revision that it was tested on, and if the feature is on. You can select a different value there. If the panel is too old for a feature, if its revision is not known, or if the feature disturbs a real iAqualink, you must accept the risk before you can turn the feature on. The app keeps the selection in the [saved settings](#saved-settings) and uses it after a restart. The card cannot change an option that is on the command line. The app shows the card only if it has a settings file.

The log shows the result when the app has read the revision, and again if it then finds a real iAqualink (`Features for a panel with ...`). `--jandy-disable-emulation` turns all of them off. The app also stops its replies for a time after a late reply, with each value of these options. For the sources of the revisions, see [aqualink_rs_revisions.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/aqualink_rs_revisions.md).

### Faster commands

For each command, the app uses the fastest route that the panel supports, and tries the next route if that one cannot do the command. The table of routes is in `src/jandy/devices/command_routes.cpp`, and the minimum panel revision for each is in `src/jandy/startup/jandy_panel_features.cpp`.

| Command | Routes, fastest first |
| --- | --- |
| Switch an auxiliary | Serial Adapter, one message, AqualinkTouch, OneTouch |
| Switch a heater, or select pool or spa | Serial Adapter, one message |
| Temperature set point | One message, Serial Adapter, AqualinkTouch, OneTouch |
| Level of a dimmer, colour of a light | One message |
| Chlorinator output and boost | AqualinkTouch, OneTouch |
| Controller programs | AqualinkTouch, OneTouch |

The OneTouch changes the chlorinator output by 5% for each key press. The AqualinkTouch sends the complete value. But the app stops its own iAqualink emulation if there is a real iAqualink, so on such a system only the fast touch panel and the OneTouch route remain.

`--jandy-fast-touch-panel` adds one more emulated AqualinkTouch. The app adds it only at an address that the panel probed three times without an answer. With `auto`, the app does not add it if you select the devices with `--jandy-device-type`, or if the app already emulates an AqualinkTouch. If a device answered at an address before, the app does not use that address. After a quick restart, the panel can still send messages to the address that the app used before. The app then waits until the panel probes that address again, which can take approximately one minute. The address `0x33` is for a real iAqualink, so the app does not use it.

`--jandy-one-message-setpoints` also adds the `0xA0` to `0xA2` half of that panel. The app then sends a temperature set point in one message. If the panel does not report the new value in approximately 8 seconds, the app sends the command through the next route, and uses that route until you start it again.

If you change the pool and the spa set point at almost the same time, both go in one message.

`--jandy-one-message-switching` sends on/off commands for the filter pump, the heaters, the spa mode, and the auxiliaries in one message. The panel changes the state each time it gets such a command, so a repeated command switches the wrong way. The app thus reads the state immediately before the command, sends nothing if the state is already correct, and never sends a command again. Before the first command, it sends a refresh, which switches nothing. If the panel does not do that, the app sends no on/off commands on this route. The app does not use this route for heaters on a panel that is not a combination pool and spa panel. For dimmers and colour lights, it uses this route only with `--jandy-one-message-lights`.

`--jandy-one-message-lights` sets the level of a dimmer and the colour of a colour light. Unlike an on/off command, such a command contains the complete value, so the panel cannot switch the wrong way. The app reads the type of the light immediately before the command, and sends nothing if the auxiliary is a plain relay. To change a colour, the panel switches the light off and on, some lights for 30 seconds or more. If you switch the light off in that time, it can come on again. It switches all equipment on the same relay with it. **Do not set a colour if other equipment, for example a cleaner, uses the same circuit.** The app knows a colour light only if you assigned its make in the setup menu of the panel. We tested this on the training emulator of the manufacturer (T.0.1), and not on a real panel.

`--jandy-change-notices` asks the panel to report each change of the equipment. After a report, the app reads the status at the next poll. The panel keeps only one list of devices to report, and this list replaces the list of a real iAqualink. If you set the option from `on` to a different value, the panel can keep the list until the iAqualink starts again. If the panel does not take the answer of the app, the app writes a warning to the log and continues without change notices.

**Warning:** Each more address is also one more place where a late reply can operate the wrong equipment. On a slow network link, set `--jandy-fast-touch-panel off`. See [Late replies](hardware-rs485-connectivity.md#late-replies).

#### Faster commands and a real iAqualink

The panel sends each status page to only one iAqualink. In a test on a REV T panel, the app had an AqualinkTouch at `0x30` and an iAqualink at `0xA0` beside a real iAqualink. The panel then sent the pages that the real one asked for to the app: 1,429 of 1,437 in 25 minutes. The phone app showed the pool as offline.

With only the AqualinkTouch at `0x30`, the real iAqualink got all its pages in two tests on the same panel (December 2026), and it stayed online. The app also changed the chlorinator output through `0x30`.

With `auto`, the app thus does this if there is a real iAqualink or AqualinkTouch on the bus:

- On REV T or later, it adds the AqualinkTouch, but not the iAqualink at `0xA0`. The one-message commands and the change notices stay off.
- On an earlier revision, it adds none of these panels, because there was no test.

The app finds a real iAqualink after three answers in sequence. If one appears after the app added both panels, the app stops both, and does not add them again before a restart. The app then uses the other routes, and it does not read the changes of the equipment as quickly.

With `on`, the app adds the panel for the feature also beside a real iAqualink, and writes a warning to the log. If the iAqualink phone app shows the pool as offline, set the options to `auto` and restart the app. If the iAqualink stays offline, turn its power off and on.

## Pentair options

There are **no Pentair options**. The app detects the Pentair protocol from the bus automatically. The support is partial. See the [supported equipment list](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/README.md#supported-equipment-and-protocols).

## Time zone

The app uses the local time of its host for its schedules, and compares the clock of the panel with it. There is no option for the time zone:

- On a computer, the app uses the time zone of the operating system.
- In a container, set the environment variable `TZ`, for example `TZ=Australia/Melbourne`. Without it, the local time of the container is UTC.
- In the Home Assistant add-on, the Supervisor gives the time zone of Home Assistant to the app.

If the two clocks differ by five minutes or more, the app shows the `panel_clock_wrong` alert (see [Alerts](mqtt-home-assistant.md)). The computer must get its time from the network (NTP), or the comparison has no meaning.

### Correct the clock of the panel

With `--jandy-correct-panel-clock`, which is on by default, the app sets the date and time of the panel to the local time. It uses the Set Time page of the emulated OneTouch.

The app sets the clock only when all these conditions are true:

- The clocks differ by three minutes or more, and this continues for ten minutes.
- The operating system tells that a time service (NTP) keeps its clock correct. Only Linux tells this. With `chrony`, the `rtcsync` setting is necessary.
- The app has a time zone. If it operates in UTC, it changes nothing. A place with no offset must use a name such as `Europe/London`.
- The app has read all the programs of the panel, and no program starts or stops between the two times, or in the five minutes before or after them. Otherwise the panel could miss a start or do it two times.
- The hour does not change in the next five minutes.

The app presses a key only when the panel highlights the field that it expects. In all other cases, it leaves the page and tries again after an hour. After three tries without a good result, it stops until the next restart. The log gives the reason when the app waits (`devices` channel, `Panel clock:`).

### Select the pattern of the laminar jets

With `--jandy-laminar-pattern`, the app selects the pattern of a laminar pulse controller in the menus of an emulated OneTouch. An auxiliary must have the label `Laminar Plsr`. The panel opens the list of patterns only when it switches that auxiliary on. Thus:

- If the lights are off, the command also switches them on.
- If the lights are on, the panel first switches them off, which takes 5 seconds, and then on again.
- `NoPulse` gives a steady light. It does not switch the lights off.

If the app cannot select the pattern, the lights stay on with the previous pattern. The pages come from the training emulator of the manufacturer (T.0.1). We did not test this on a real panel.

### Change the settings of a ChemLink

With `--jandy-chemlink-editing`, the **Water chemistry** card of the Detailed view has the button **Change settings**. The [API](usage-and-api.md#post-apiequipmentchemistrycontroller) and [MQTT](mqtt-home-assistant.md) can change the same settings. **These settings control how much chemical the feeders add. Know what a value does before you change it.**

- You can change the targets, the alert limits, the feed times, the delays, "WAIT PH" and "STOP PH". The type of feeder, acid or base, the dates, the calibration and the manual feed stay at the panel.
- The app accepts only the values that the menu of the panel has. Each target must be between its two alert limits, which the panel does not examine.
- The app changes the settings in the menus of an emulated OneTouch, one after the other. It saves a value only when the panel shows the requested one. If the panel shows something different, the app leaves the page without saving.
- The change is `Applied` only when the panel sends the new settings to the ChemLink.
- The user needs the permission `equipment.control.chlorinator`.

The pages come from the training emulator of the manufacturer (T.0.1). We did not test this on a real panel.

### Change the set points of the panel menus

With `--jandy-set-point-editing`, the **System** card of the Detailed view has the button **Change set points**. The [API](usage-and-api.md#post-apiequipmentsetpoints) and [MQTT](mqtt-home-assistant.md) can change the same values. **The freeze protection starts the pumps when the air is colder than its set point. A lower set point protects the pipes less.**

| Set point | Panels | Values |
| --- | --- | --- |
| Freeze protection | All | 34 to 42 °F, or 1 to 5 °C |
| Second pool set point ("TEMP2") | Only a pool, or only a spa | From 34 °F or 1 °C, and lower than the first set point |

- The app uses the quickest route that it has: the pages of the fast touch panel, or the menus of an emulated OneTouch. If the one-message set points are on, the second pool set point goes in one message. The freeze protection has no such message.
- The change is `Applied` only when the panel shows the new value. On the touch panel, the app opens the freeze protection page a second time for this.
- The app does not change which equipment has the freeze protection, or the "Maintain" setting. Change those at the panel.
- The user needs the permission `equipment.control.setpoints`, the same as for the pool and the spa set points.

The pages come from the training emulator of the manufacturer (T.0.1). We did not test this on a real panel.

### Change the Spa Link buttons

With `--jandy-spa-link-editing`, the Settings page has a card for the eight buttons of the Spa Link remote. First read the buttons from the panel, then select the new functions and save them. This also needs an emulated OneTouch.

It is on by default. If a page of the panel is not as the app expects, the app stops and changes nothing.

- The app uses the System Setup menu of the panel. This can take some minutes, and the emulated OneTouch cannot do other commands during that time.
- The app changes only the buttons that you changed on the card. It does not change the number of Spa Links, and it operates only with a panel that has one.
- After each change, the app compares the button with the list of the panel. If they are different, it reports a failure.
- If the panel has more than one function with the same name, each one has a number, for example "Swim Jet (2)". The number is its position in the list of the panel. The panel does not show which of them a button has now.

## Developer and replay options

These options are for diagnostics, and to record and replay bus traffic. For the procedures, see [RECORD_REPLAY.md](RECORD_REPLAY.md).

| Option | Short | Type | Default | Description |
| --- | --- | --- | --- | --- |
| `--dev-mode` | | flag | off | Enable developer mode. `--replay-filename` requires it. |
| `--replay-filename` | | string | none | Replay file that supplies the test data. |
| `--simulated-pool` | | flag | off | Use a simulated controller and pool in place of a serial port, to try the app without a pool. `--simulated-pool` requires `--dev-mode`. See [Simulated pool](#simulated-pool). |
| `--record-serial` | | string | none | Record the serial port data to a file, so that you can replay it later. A relative path starts from the working directory. `--capture-directory` does **not** apply. |
| `--capture-directory` | | string | `captures` | Directory for the captures that you start from the Diagnostics page or `POST /api/diagnostics/recording`. A relative path starts from the working directory. The app makes the directory at the first recording. |
| `--decode-to-master` | | flag | off | Decode and log the RS-485 frames that go to the master (`0x00`). This only observes the bus. |
| `--replay-frame-period` | | uint32 | `15` | Time between frames in a replay, in milliseconds. `0` = as fast as possible. |
| `--replay-speed` | | double | `1.0` | Speed factor of a replay, applied to `--replay-frame-period` (>1 faster, <1 slower). |
| `--tracy` | | bool | `false` (`true` in a debug build) | Turn the Tracy profiler on or off. The choice on the Settings page overrides this option. **Security:** Tracy has no password. While it is on, other devices on your network can connect to it and read data of the app. See [Performance profiling](profiling.md). |
| `--profiler` | | enum | none | Profiling tool: `tracy`, `uprof`, or `vtune`. `tracy` is the same as `--tracy true`. |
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
- *each* `--loglevel-<channel>` option (all 18).

You cannot use it with `--record-serial`. For a full command, see [Developer replay](#developer-replay).

## Non-obvious behaviors and gotchas

- **The command line overrides the configuration file.** The file cannot change an option that is on the command line.
- **The saved settings also override the configuration file.** If a change to the file has no effect, look for the option or its group in the [saved settings](#saved-settings).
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
| Backup | conflict | `--backup-to`, `--backup-history-to` ↔ `--restore-from`, `--restore-history-from` |
| MQTT | dependency | `--ha-child-devices` requires `--home-assistant` |
| Jandy | conflict | `--jandy-disable-emulation` ↔ `--jandy-device-type` |
| Jandy | conflict | `--jandy-disable-emulation` ↔ `--jandy-device-id` |
| Jandy | dependency | `--jandy-device-id` requires `--jandy-device-type` |
| Jandy | dependency | `--jandy-one-message-setpoints` requires `--jandy-fast-touch-panel` |
| Jandy | dependency | `--jandy-one-message-switching` requires `--jandy-fast-touch-panel` |
| Jandy | dependency | `--jandy-change-notices` requires `--jandy-fast-touch-panel` |
| Jandy | dependency | `--jandy-one-message-lights` requires `--jandy-fast-touch-panel` |
| Developer | conflict | `--replay-filename` ↔ `--record-serial` |
| Developer | conflict | `--replay-filename` ↔ `--simulated-pool` |
| Developer | conflict | `--tracy` ↔ `--profiler` |
| Developer | dependency | `--replay-filename` requires `--dev-mode` |
| Developer | dependency | `--simulated-pool` requires `--dev-mode` |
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

### Simulated pool

This example starts the app with a simulated RS-8 Combo controller. No hardware is necessary, and the app does not open a serial port. The device options are the ones that the simulated controller answers. With `--history-db`, the app also adds 30 days of simulated data to an empty history. Use a new database file for this. The [browser demo](browser-demo.md) uses the same options.

```bash
aqualink-automate \
  --dev-mode --simulated-pool \
  --jandy-device-type onetouch serialadapter --jandy-device-id 0x41 0x48 \
  --http-port 18080 --address 127.0.0.1 --disable-https \
  --history-db simulated.db
```

### Developer replay

This command has all the necessary options. The UI tests use a similar command:

```bash
aqualink-automate \
  --dev-mode \
  --replay-filename test/fixtures/sample_session.cap \
  --tracy false \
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
