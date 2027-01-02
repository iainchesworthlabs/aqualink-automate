# Running as a Home Assistant add-on

*For pool owners who use **Home Assistant OS** or **Supervised**, and who want Home
Assistant to install, start and update Aqualink Automate. You do not use Docker. For the
MQTT topics and entities, see [MQTT and Home Assistant integration](mqtt-home-assistant.md).*

## What this is

A Home Assistant **add-on** is a container that the **Supervisor** operates for you. You
add this project as a custom repository, click **Install**, and complete a settings form.
Home Assistant then downloads the image, starts it, starts it again after a failure, and
installs updates. The add-on uses the same multi-arch image that the project publishes.
It does not build the app again.

The add-on files are at the root of this repository, in
[`aqualink-automate/`](https://github.com/iainchesworthlabs/aqualink-automate/tree/main/aqualink-automate)
and `aqualink-automate-edge/`, with `repository.yaml`. For the reasons for the design, see
[docs/design/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/design/homeassistant-addon.md).

## Requirements and scope

- **Home Assistant OS** or **Home Assistant Supervised**. Add-ons need the Supervisor, so
  you cannot install them on **HA Container** or **HA Core**. On those systems, use the
  [`docker-compose.yml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docker-compose.yml)
  file of the project or a native package (see [INSTALL.md](INSTALL.md)).
- A host with the **`aarch64`** architecture (64-bit Pi 4/5, most HAOS installations) or
  the **`amd64`** architecture. The add-on does **not support** 32-bit `armv7`/`armhf`
  hosts, and it does not show in the store on them.
- An RS-485 connection to the panel. Use a USB-RS485 adapter on the Home Assistant host,
  or a serial-over-ethernet adapter on the LAN. For the wiring, see
  [RS-485 connectivity](hardware-rs485-connectivity.md).

## Install

The address ends with `#main`, which is the branch with the released versions. Without it,
Home Assistant uses the development branch, and can show a version before its image exists.

1. Go to **Settings → Add-ons → Add-on Store**.
2. Open **⋮ → Repositories** and add
   `https://github.com/iainchesworthlabs/aqualink-automate#main`.
3. Install **Aqualink Automate**.
4. Set the configuration (see below).
5. Click **Start**.

The repository has two channels:

- **Aqualink Automate** is the stable channel.
- **Aqualink Automate (Edge)** is the beta channel. It uses the newest prerelease.

There is no stable release before version 1.0. Until then, the two channels have the
experimental mark and use the newest release.

**Important:** Do not operate the two channels on the same panel at the same time. They
use the same serial device and the same MQTT topics.

## Configuration

The options form sets the options of the app (see the
[Configuration reference](configuration.md)). These are the primary options:

- **Serial.** Select the protocol in `serial_protocol`:
  - **`usb`** for a local device (a USB-RS485 adapter or a built-in UART). This sets
    `--serial-port`.
  - **`rfc2217`** or **`rawtcp`** for a serial-to-ethernet adapter. This sets
    `--remote-serial-port`. `rfc2217` is correct for most adapters. `rawtcp` is a plain TCP
    stream.

  Then set the device or address in `serial_port`. For `usb`, type a path (we recommend
  `/dev/serial/by-id/…`). For a network protocol, type a **`host:port`**.
- **Connection to Home Assistant.** `home_assistant_integration` selects how Home Assistant
  gets the equipment. `mqtt` is the default and gives all the controls and readings. `matter`
  gives the basic controls and does not need a broker. With `matter`, the add-on ignores the
  MQTT options, and you must also install the [Matter bridge add-on](#matter). For the
  differences, see [MQTT or Matter](MATTER.md#mqtt-or-matter).
- **MQTT.** We recommend `mqtt_mode: auto`. The add-on then finds the broker of Home
  Assistant through the Supervisor, and you do **not** type MQTT credentials. `manual` uses
  the broker fields. `disabled` sets MQTT to off. With `home_assistant_discovery`, your
  equipment shows as Home Assistant entities. At the first start, the add-on makes a
  unique device identifier and stores it in `/data`. Your equipment thus stays the
  **same** Home Assistant device after restarts and updates. If you uninstall the add-on,
  the identifier is lost. The stable and edge channels have different identifiers. To keep
  the entities of an earlier installation, set `ha_device_id` to its identifier
  ([steps](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/aqualink-automate/DOCS.md#keep-your-entities-after-a-reinstall)).
- **Web UI.** Home Assistant supplies the UI through **ingress**. After an update of the add-on, an
  open page loads the new version when nobody has used it for one minute. To open it, use the
  sidebar or **Open Web UI**. Your Home Assistant login protects it, and it is **not
  available on the LAN**. The authentication of the app is thus off by default.
- **Quick Controls.** For people who only want to use the pool or the spa, the UI has a screen
  with large buttons. To open it, select the house icon in the top bar. See
  [Quick Controls](usage-and-api.md#quick-controls).
- **Direct access.** A wall panel and a reverse proxy cannot use the sidebar. Set
  `direct_access` to on, and the add-on opens port `8099` on the Home Assistant host. See
  [Direct access](#direct-access).
- **Login.** The direct port has no login by default. This is a valid selection on a
  network that you trust. To add a login, enable `enable_auth` with `auth_username` and
  `auth_password`. The app creates the administrator when you first enable this.
  `/api/health` stays open for the watchdog.

  If `home_assistant_sign_in` is also on, the app uses the Home Assistant user of each
  person who opens the UI from the sidebar. For this, `run.sh` enables
  [proxy sign-in](SECURITY.md#sign-in-through-a-reverse-proxy) only for the ingress address
  of the Supervisor (`172.30.32.2`). The direct port thus continues to require a password.
  Home Assistant does not send groups. `home_assistant_sign_in_group` gives the same app
  group to all persons.
- **Functions that Home Assistant already has.** The authentication, history, and
  scheduler of the app are **off by default**. To use the versions in the app, enable
  `enable_auth`, `enable_history` or `enable_scheduler`. The app stores this data in
  `/data`. It always stores the UI preferences and an equipment cache there.
- **Logging.** Set `log_level` to `info`, `debug`, or `trace`. The log shows in the **Log**
  tab. There are two more options to find problems. `log_channels` gives more detail for
  specific channels (`devices=debug,navigation=debug`). `log_to_file` adds a JSON log file
  with timestamps. See [Debugging a live add-on](#debugging-a-live-add-on).
- **Home Assistant companion package.** `install_companion_package` is off by default.
  When it is on, the add-on copies its [companion package](homeassistant-companion.md) into
  the configuration directory of Home Assistant at each start. The blueprints go to
  `blueprints/`, and then show in **Settings → Automations & Scenes → Blueprints**. The
  helpers package and the dashboards go to `aqualink-automate/`, and have no effect until you
  [add them](homeassistant-companion.md#add-on-auto-install-optional). For this, the add-on uses **read and
  write access to the configuration directory of Home Assistant**. It only adds or updates
  files in these two folders, and it does not change `configuration.yaml`. You can also get the
  blueprints without this option: import them from the
  [docs](homeassistant-companion.md#blueprints), or download the release zip.

## Direct access

When `direct_access` is on, the web UI and the HTTP API are available at
`http://<address of Home Assistant>:8099`, without the Home Assistant login. `run.sh` sets the
host port through the Supervisor, and restarts the add-on one time. If a different program uses
port `8099`, the add-on writes a warning and continues without direct access. Then set a
different host port for `8099/tcp` in the **Network** panel. If you set `direct_access` to off
again, the add-on closes the port that it opened. It does not change a port that you set in the
**Network** panel.

### https for direct access

Set `direct_access_https` to on to use `https` on the direct port. The address is then
`https://<name of Home Assistant>:8099`. `certfile` and `keyfile` are the names of the files in
the `/ssl` folder of Home Assistant. The usual names are `fullchain.pem` and `privkey.pem`.

- Ingress and the watchdog need `http` on container port `8099`. Thus the app listens for
  `https` on container port `8443`, and `run.sh` connects host port `8099` to it. It closes the
  `http` port that it opened. For a different host port, set `8443/tcp` in the **Network** panel.
- The certificate must be for the name or the IP address in the address. The file must have the
  complete chain. A wall panel can
  [accept your own certificate](photo-frame-panel.md#accept-your-own-certificate).
- `run.sh` examines the files first, because the app does not start with incorrect files. If
  there is an error, the log shows it, and the app starts without `https`. The sidebar and the
  pool controls continue to operate. `run.sh` then does not change the open ports. If you
  change from `http` to `https` with incorrect files, the `http` port thus stays open.
- After you renew the certificate, restart the add-on. Until then, the app uses the old one.

**Security:** All persons on your network can use this port. Select one of these:

- **No login.** Keep `enable_auth` off if you trust all persons and devices on your network.
- **Login.** Set `enable_auth` to on. A wall panel then gets
  [its own access](SECURITY.md#wall-panels), and nobody types a password on it. You select the group that controls what the panel can do.

Do not make the port available on the internet without a login.

To connect a panel or a proxy such as Nginx Proxy Manager, see [Wall panels](panels.md) and
[Use a reverse proxy](panels.md#use-a-reverse-proxy).

## Serial captures

The **Diagnostics → Serial Recording** card in the web UI records the raw RS-485 traffic.
In a container, the default capture directory (`<cwd>/captures`) is lost at a restart, and
you can open it only with a Docker shell. For this reason, `run.sh` sets a different
directory:

```
--capture-directory /config/captures
```

In the container, `/config` is the **`app_config`** map of the add-on. On the host, the
captures are in `/app_configs/<slug>/captures` (`/addon_configs/…` before Supervisor
2026.07). The **Info** page of the add-on shows the `<slug>`. For a custom repository, the
slug has a repository prefix (example: `13e07eae_aqualink_automate_edge`). The files stay
after restarts and updates. You can open the folder with the **Samba** or **File editor**
add-on, and a terminal is not necessary.

The add-on uses `app_config` and not `share`, for two reasons. A `share` map gives access
to the files of other add-ons, which this function does not need. Also, Home Assistant
removes the captures when you remove the add-on.

The Diagnostics page also lists the captures on the server, and each one has a
**Download** button. You cannot download a capture that is larger than 64 MiB there. Copy
it from the folder above. For more data, see
[Serial record / replay](RECORD_REPLAY.md).

## Debugging a live add-on

You do not need to stop the add-on or build it again to find a problem. The table starts
with the method that uses the fewest resources.

| Need | Use | Stays after a restart? |
|---|---|---|
| See what the add-on does | The **Log** tab. The app logs usual web requests only at `debug`, so `info` shows mainly important events. | Recent records only |
| Get more detail from one area immediately | **Diagnostics → Log Levels** in the web UI (`POST /api/diagnostics/logging`). You set each channel, and no restart is necessary. | No |
| Get more detail from one area after each restart | `log_channels` (example: `devices=debug,navigation=debug`). This sets the `--loglevel-<channel>` flags. A channel level overrides `log_level`. | Yes |
| Keep a long history with timestamps | `log_to_file`. This sets `--log-file /config/logs/aqualink-automate.log --log-file-format json`. The app rotates the file and keeps approximately 50 MiB. The Log tab keeps its text format. | Yes |
| See all the data on the RS-485 bus | **Diagnostics → Serial Recording**. This makes a `.cap` file in `/config/captures`. You can replay it with `--dev-mode --replay-filename` ([Record / replay](RECORD_REPLAY.md)). | Yes |

Obey these two rules:

- **Use `log_channels`, and not `log_level: debug`.** At `debug`, the `serial`, `protocol`
  and `messages` channels write a record for each frame. They fill the Log tab in a few
  seconds and hide the records that you need. The `.cap` file has all the bytes at all log
  levels, so the log needs only the *decisions* (`devices`, `navigation`, `scraping`).
- **Use `log_to_file` when you must know the time of an event.** The text log has only a
  sequence number. The JSON records in the log file have a `ts` value, so you can compare
  them with a capture or a Home Assistant history graph.

**To see a problem again on a development machine:**

1. Record a capture in the add-on.
2. Download it from the Serial Recording card.
3. Replay it with a local build (`--dev-mode --replay-filename <file>.cap`). The replay
   uses the same decode and command code, and does not change the pool equipment.

### Profile a live add-on

If the add-on is slow, the [Tracy profiler](profiling.md#tracy-workflow) shows where the time
goes:

1. In the **Network** panel of the add-on, turn on **Show disabled ports**, and type `8086` next
   to `8086/tcp`. Save, and restart the add-on.
2. In the web UI, turn on **Settings → Profiling → Tracy profiler**.
3. Connect the Tracy GUI to the address of Home Assistant.
4. Turn the setting off, and remove the port.

**Security:** Tracy has no password. While the setting is on and the port is open, other devices
on your network can read data of the app.

### Attach a debugger

You cannot attach a debugger to the add-on. If your adapter is a network serial server
(`rfc2217` or `rawtcp`), you can debug with the real panel. Stop the add-on, then start a
local build with the same `host:port`.

**Important:** Do not operate the add-on and the local build at the same time. They use
the same bus addresses.

## Matter

To use the equipment in Apple Home, Google Home, Alexa or SmartThings, install a second
add-on from the same repository: **Aqualink Matter Bridge (Edge)**. It operates with the
stable channel and the Edge channel of Aqualink Automate.

You can also use it for Home Assistant itself, as an alternative to MQTT:

1. In the main add-on, set `home_assistant_integration` to `matter`, and restart it.
2. If Home Assistant used MQTT before, delete the **aqualink-automate** device in
   **Settings → Devices & Services → MQTT**.
3. Install and start the bridge as shown below.
4. Pair the bridge with Home Assistant. See [Pairing](MATTER.md#pairing). Home Assistant refuses
   the test certificate of the bridge until you change a setting for this.

If Home Assistant uses MQTT, do not pair the bridge with it. It then shows each device two times.
The bridge writes a reminder about this in its log.

To install the bridge:

1. Install and start **Aqualink Matter Bridge (Edge)**. The defaults are correct for most
   installations.
2. Open its **Log** tab, and find the manual pairing code.
3. Type the code in your smart-home app. See [Pairing](MATTER.md#pairing).

| Option | Function |
|---|---|
| `app_url` | Address of the app. If it is empty, the add-on finds Aqualink Automate on the same Home Assistant. |
| `api_token` | API key. Necessary only if `enable_auth` is on in the main add-on. |
| `matter_port` | UDP port for Matter on the host (default `5540`). |

It is a separate add-on because Matter requires the host network. On the host network, the main
add-on would lose its network isolation and its **Network** port settings. Only persons who
install the bridge use the host network. The bridge uses the image of the main add-on. Its
status port (`48099`) is available only on the host itself.

To add optional sensors or the chlorinator to the home app, use **Settings → Smart Home (Matter)** in the main web UI.
See [Optional sensors](MATTER.md#optional-sensors).

The Matter card in the main web UI continues to show "Matter disabled", because the bridge is
in a different container.

## Notes

- This add-on does not contain an active **Matter** bridge. For Matter, install the second
  add-on. See [Matter](#matter).
- The add-on has the same version as the app release that it uses.
