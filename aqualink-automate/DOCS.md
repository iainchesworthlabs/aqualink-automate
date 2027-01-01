# Aqualink Automate

This add-on controls and monitors your Jandy/Zodiac pool equipment over
RS-485. The equipment shows in Home Assistant automatically through MQTT discovery. You
do not use Docker or a command line, because the Supervisor operates the container.

## Requirements

- **Home Assistant OS** or **Supervised**. Add-ons need the Supervisor, so you cannot
  install them on HA Container or HA Core. On those systems, use the
  `docker-compose.yml` file of the project.
- An RS-485 connection to your pool control panel. Use one of these:
  - a **USB-RS485 adapter** in a USB port of the Home Assistant host
  - a **serial-over-ethernet adapter** on your network.
- For automatic Home Assistant entities: the **Mosquitto broker** add-on, or a different
  MQTT broker that is configured in Home Assistant.

## Installation

1. In Home Assistant, go to **Settings → Add-ons → Add-on Store**.
2. Open the **⋮** menu (top right), select **Repositories**, and add
   `https://github.com/iainchesworthlabs/aqualink-automate#main`.
   The address ends with `#main`, which selects the released versions. If you added the
   repository before without `#main`, do not change it. Home Assistant continues to use the
   released versions. A different address is a different repository for Home Assistant, and
   you must then install the add-on again.
3. Find **Aqualink Automate** in the store and click **Install**. The add-on downloads a
   **prebuilt image** for your architecture. It does not compile software on your device.
4. Set the configuration (see below).
5. Click **Start**.
6. Click **Open Web UI**, or use the **Aqualink** entry in the sidebar.

## The web UI

Home Assistant supplies the UI through **ingress**. To open it, use the sidebar or the
**Open Web UI** button of the add-on. Your Home Assistant login protects this path, so
the authentication of the app is off by default. Ingress does **not** make the UI
available on your LAN.

**Quick Controls** is a screen for people who only want to use the pool or the spa. To open
it, select the house icon in the top bar. To select the equipment that it shows, go to
**Settings → Quick Controls** in the web UI.

Ingress is **only** for the web UI in a browser. MQTT, serial, and Home Assistant
discovery do not use it.

The direct LAN port is **separate and optional**. By default it has no host port, and the
**Network** panel shows it only when **"Show disabled ports"** is on. The UI in the
sidebar does not need this port.

### Direct access on the local network

A wall panel and a reverse proxy cannot use the sidebar, because it needs a Home Assistant
login. For these, open the direct port:

| Option | Description |
|---|---|
| `direct_access` | Off by default. When this is on, the web UI and the HTTP API are also available at `http://<address of Home Assistant>:8099`. The add-on restarts one time to open the port. If you set the option to off again, the add-on closes the port. |
| `direct_access_https` | Off by default. When this is on, the direct port uses `https`, and the address is `https://<name of Home Assistant>:8099`. The sidebar does not change. |
| `certfile` / `keyfile` | The names of the certificate and of its private key in the `/ssl` folder of Home Assistant. The usual names are `fullchain.pem` and `privkey.pem`. |

To use a different port, keep the option off and set a host port for `8099/tcp` in the
**Network** panel. If you use `https`, set the host port for `8443/tcp` in its place.

**https.** The certificate must be for the name or the IP address that you type in the address,
and the file must have the complete chain. If the add-on cannot use the files, it writes an
error in the log and operates without `https`. It then opens no new port. The sidebar and the
pool controls continue to operate. After you renew the certificate, restart the add-on.

**Warning:** The direct port has **no login by default**, so all persons on your network can
use the pool controls. If you do not want this, enable **Require web UI login** (see below).
Do not make the port available on the internet without the login.

**Wall panel.** Type the address above in the settings of the panel. If the login is on,
select **Connect a wall panel** on the panel. Then open the UI from the sidebar, go to
**Administration → Kiosk**, select the group of the panel, and approve the code that the
panel shows. The panel then connects without a login.

**Nginx Proxy Manager.** Add a proxy host with these values:

- Scheme: `http`, or `https` if `direct_access_https` is on
- Forward hostname: the IP address of Home Assistant
- Forward port: `8099`
- **Websockets Support**: on. Without it, the UI shows "Connection to server lost".

### Require web UI login

| Option | Description |
|---|---|
| `enable_auth` | Off by default, because ingress supplies the login. Set this to on to require a login to the app. This is mainly for the direct LAN port, or if you want users in the app. |
| `auth_username` / `auth_password` | The administrator that the app creates the first time that you enable the login. **Set a password with a minimum of 12 characters.** When `enable_auth` is on, the add-on does not start with a shorter password. The app stores users in `/data`, so this account stays after restarts. If you change `auth_password` here later, the existing account does **not** change. Change that password in the app. |
| `home_assistant_sign_in` | Off by default. When this and `enable_auth` are on, the app uses the Home Assistant user of each person who opens the UI from the sidebar. |
| `home_assistant_sign_in_group` | The app group for all persons who sign in that way (example: `Administrators`). If the field is empty, they get no access by default. |

When the login is enabled, you must sign in through ingress **and** through the direct
port, unless you set `home_assistant_sign_in` to on. The direct port always requires a
password.

**Sign in with Home Assistant.** The first time that a Home Assistant user opens the UI from
the sidebar, the app creates an account for that user. Home Assistant does not tell the app
who is an administrator, so all users get the same `home_assistant_sign_in_group`.

To give different access to different persons:

1. Keep `home_assistant_sign_in_group` empty.
2. Sign in as the `auth_username` administrator. In the sidebar, first sign out, and then use
   the username and the password.
3. Set the groups of each user in **Administration**.

A change to the group applies when the user signs in again, or after a maximum of 24 hours.

The `/api/health` endpoint stays open, so the add-on watchdog continues to operate.

## Configuration

### Serial connection

There are two fields. First select the **`serial_protocol`**. Then type the
**`serial_port`** (the device or the address).

| `serial_protocol` | `serial_port` to type |
|---|---|
| **`usb`** — a local USB-RS485 adapter or built-in UART | A device path. **We recommend `/dev/serial/by-id/usb-…`**, because it does not change after a restart. You can also use `/dev/ttyUSB0` or a different path. |
| **`rfc2217`** — a network serial adapter (telnet transport, correct for most adapters) | The **`host:port`** of the adapter. Examples: `192.168.1.50:8899`, `adapter.example.com:9001`. |
| **`rawtcp`** — a network serial adapter (plain TCP stream) | The **`host:port`** of the adapter, as above. |

The add-on makes USB adapters available in the container automatically (`uart`).

*To find a device path:* go to **Settings → System → Hardware**, which lists the serial
devices of the host. As an alternative, use the Terminal add-on
(`ls -l /dev/serial/by-id/`).

### MQTT / Home Assistant

| Option | Description |
|---|---|
| `home_assistant_integration` | How Home Assistant gets your equipment. `mqtt` (default): all the controls and readings, with the options below. `matter`: the basic controls, without a broker. The add-on then ignores the options below. See [Matter as an alternative](#matter-as-an-alternative). |
| `mqtt_mode` | `auto` (recommended): use the broker that Home Assistant already uses. No other MQTT settings are necessary. `manual`: use the broker settings below. `disabled`: no MQTT. |
| `mqtt_host`, `mqtt_port`, `mqtt_username`, `mqtt_password`, `mqtt_tls` | Used only when `mqtt_mode` is `manual`. In `auto` mode, the Supervisor supplies them. |
| `home_assistant_discovery` | Publish discovery data, so that your pool devices show in Home Assistant automatically. |
| `ha_device_id` | To use the ID that the add-on made for this installation, keep this field empty. See [Keep your entities after a reinstall](#keep-your-entities-after-a-reinstall). |
| `ha_child_devices` | Show the pool, the spa, and each chlorinator as separate devices below the main device. Off by default. This requires Home Assistant 2026.11 or later. An earlier version rejects all the entities. |

With `mqtt_mode: auto` and the Mosquitto add-on, the add-on finds the broker through the
Supervisor. You do **not** type MQTT credentials.

#### Matter as an alternative

1. Set `home_assistant_integration` to `matter`, and restart this add-on.
2. If Home Assistant used MQTT before, delete the **aqualink-automate** device in
   **Settings → Devices & Services → MQTT**. If you do not, its old entities stay as unavailable.
3. Install and start **Aqualink Matter Bridge (Edge)** from the same repository. The pairing
   code is in its **Log** tab.
4. Pair it with Home Assistant. See the
   [Matter guide](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/MATTER.md#mqtt-or-matter).
   The guide also has a list of what Home Assistant shows with each method.

To use Apple Home or a different app in addition to Home Assistant, keep `mqtt`. Pair the bridge
only with the other app. If you pair it with a Home Assistant that uses MQTT, each device shows
two times.

#### Device ID

At the first start, the add-on makes a unique Home Assistant device identifier and stores
it in `/data`. Your equipment thus stays the **same** device after restarts and updates.
You do not configure a device ID.

**TLS with certificates.** If the broker uses TLS, put the certificate files in the
**`/ssl`** share of Home Assistant (use Samba or the File editor). In the options, type
only the **file name**.

| Option | Description |
|---|---|
| `mqtt_tls_skip_verify` | Do not verify the certificate of the broker. You can use this for a self-signed broker, but it is not secure. We recommend a CA certificate as an alternative. |
| `mqtt_ca_cert` | File name in `/ssl` of the CA certificate that signed the certificate of the broker (for a private or self-signed broker). |
| `mqtt_client_cert` / `mqtt_client_key` | File names in `/ssl` for mutual TLS. Set **the two options or neither**. |

#### Keep your entities after a reinstall

Home Assistant identifies your pool device by a device ID. The add-on makes this ID at its
first start. If you uninstall the add-on, the ID is lost. The stable and edge channels have
different IDs. With a new ID, Home Assistant makes a second set of entities with `_2` in
their IDs, and the history stays with the first set.

To keep the first set:

1. Find the earlier ID. Before you uninstall the add-on, copy the ID from the add-on log,
   which shows it at each start. If you already installed the add-on again, start it. Then
   look in its log for a warning with the name of a different Aqualink Automate device.
2. Set `ha_device_id` to the earlier ID and restart the add-on.
3. If there is a second device in Home Assistant, delete it (**Settings** >
   **Devices & services** > **MQTT**).

If two add-ons operate at the same time, do not give them the same ID.

### App features that default to Home Assistant's

These features are **off by default**, because Home Assistant already has them. Enable one
only if you want the version in the app. The app then stores its data in `/data`.

| Option | Description |
|---|---|
| `enable_history` | History that the app records. Off by default, because Home Assistant usually records the history. |
| `enable_scheduler` | Schedules that the app operates. Off by default, because Home Assistant has automations and schedules. |

### Other

| Option | Description |
|---|---|
| `log_level` | `info` (default), `debug`, or `trace`. The log shows in the **Log** tab of the add-on. |
| `log_to_file` | Off by default. The add-on also writes a JSON log file with timestamps to its config folder, and rotates it. See [Debugging a live add-on](#debugging-a-live-add-on). |
| `log_channels` | Advanced. Empty by default. Gives more detail for specific areas, and keeps the other areas at the usual level. Example: `devices=debug,navigation=debug`. See [Debugging a live add-on](#debugging-a-live-add-on). |
| `pool_configuration` | `auto` (default), `pool-only`, `spa-only`, `combo`, or `dual`. |
| `listen_only` | Off by default. The app shows the pool status, but sends nothing to the panel and cannot operate the equipment. The panel sends some values only to a device that replies, so the app shows fewer values. |
| `jandy_allow_network_queries` | Advanced. Off by default. Has an effect only for `rfc2217` and `rawtcp`. The app then sends its routine Serial Adapter queries also when an iAqualink reports the same values. If one is late, it can operate the wrong equipment. |
| `jandy_faster_commands` | `auto` by default: the app uses the faster commands that the revision of the panel supports. For them, it emulates one more AqualinkTouch panel at a free address. If your panel also has a real iAqualink, `auto` uses only the pages of that panel, as with `pages`, and only with REV T or later. The other faster commands can take the status pages of the real iAqualink, and its phone app then shows the pool as offline. The other values turn them on also beside a real iAqualink. With `pages`, it uses only the pages of that panel. With `pages_and_setpoints`, it also sends temperature set points in one message. With `pages_and_notices`, it asks the panel to report each change of the equipment, and sends no one-message commands. With `all`, it does all of these, also if the revision is too old. Each more address is one more place for a late reply, so use `off` on a slow network link. |
| `jandy_panel_clock` | `auto` by default. With `auto` or `on`, the app sets the date and time of the panel to the time of Home Assistant if they differ by three minutes or more. It does this in the Set Time menu, and only when no program of the panel starts or stops near that time. |
| `jandy_spa_link_buttons` | `auto` by default. With `auto` or `on`, you can change what the buttons of a Spa Link do, on the Settings page of the app. The app does this in the System Setup menu of the panel. |
| `jandy_device_type` | Advanced. The device that the app emulates on the bus. `auto` (default) emulates OneTouch, IAQ, and Serial Adapter, which is correct for most panels. Select one type only if the app must emulate only that device. |
| `jandy_device_id` | Advanced. The bus address for one selected type. If it is empty, the add-on uses the default address of that type (OneTouch: 0x41). The add-on ignores this option when the type is `auto`. |

With `auto`, you can also select each of these features on the Settings page of the app (**Panel features**). An option that is not `auto` has priority over that page.

The app always stores your UI preferences and an equipment cache in `/data`. With the
cache, the dashboard shows immediately after a restart. No configuration is necessary.

### Home Assistant companion package (optional)

The add-on includes Home Assistant blueprints, a helpers package, and a dashboard. For
the contents, see the [companion package
docs](https://iainchesworthlabs.com/aqualink-automate/homeassistant-companion/).
There are three ways to get them. Only the last one uses the settings of the add-on.

- Click an import button on the docs page to import one blueprint.
- Download `aqualink-automate-homeassistant-companion-<version>.zip` from a
  [GitHub release](https://github.com/iainchesworthlabs/aqualink-automate/releases).
- Enable **`install_companion_package`** (see below).

| Option | Description |
|---|---|
| `install_companion_package` | Off by default. When this is on, the add-on copies the package into the configuration directory of Home Assistant at each start. The blueprints go to `blueprints/`. They then show in **Settings → Automations & Scenes → Blueprints**, and an import is not necessary. The helpers package and the dashboards go to `aqualink-automate/`. They have no effect until you [add them to `configuration.yaml`](https://iainchesworthlabs.com/aqualink-automate/homeassistant-companion/#add-on-auto-install-optional). **For this, the add-on uses read and write access to the configuration directory of Home Assistant.** This is more access than its other functions need, so the option is off by default. The add-on only adds or updates files in these two folders. It does not change `configuration.yaml` or other files. |

## Recording the RS-485 bus

The **Diagnostics** page of the web UI can record the raw serial traffic to a `.cap` file.
Send this file with a problem report if the app does not decode your equipment correctly.

The add-on writes captures to its own configuration folder. You can open this folder from
Home Assistant:

```
/app_configs/<add-on slug>/captures/
```

On Home Assistant releases before Supervisor 2026.07, the path is
`/addon_configs/<add-on slug>/captures/`. The **Info** page of the add-on shows the slug.
For a custom repository, the slug has a repository prefix (example:
`13e07eae_aqualink_automate_edge`). You can open the folder with the **Samba** or **File
editor** add-on. The files stay after restarts and updates, and Terminal or SSH access is
not necessary.

You can also download a capture in the browser. The **Serial Recording** card lists the
saved captures, and each one has a **Download** button. If a capture is larger than
64 MiB, you cannot download it there. Copy it from the folder above.

## Debugging a live add-on

You do not need to stop the add-on or use a different machine. Do these steps in this
sequence. Each step gives more detail, but uses more resources.

1. **Read the Log tab**, or download the *Log* of the add-on. By default it has little
   detail. The app logs usual web requests only at `debug`.
2. **Get more detail for one area.** In the web UI, go to **Diagnostics → Log Levels**.
   This card sets a level for each channel. The change applies immediately, without a
   restart. When the add-on restarts, the levels go back to your configured levels. Keep
   the add-on at `info`, and change only the channels that you need:
   - `devices` shows how the app processes commands (for example, a chlorinator change).
   - `navigation` and `scraping` show how the app moves through the OneTouch and iAQ menus.
3. **Keep a level after a restart** with `log_channels` (example:
   `devices=debug,navigation=debug`). Do not use `log_level: debug` for a long time. The
   `serial`, `protocol` and `messages` channels write a record for each frame, and they
   fill the Log tab in a few seconds.
4. **Keep a long log with timestamps** with `log_to_file`. The add-on writes
   `logs/aqualink-automate.log` in the same folder as the captures. The file is JSON, with
   one record on each line, and each record has a `ts` value. The add-on rotates the file
   and keeps a maximum of approximately 50 MB. This log is longer than the Log tab, and it
   stays after restarts.
5. **Record the bus.** To find what the panel did, record the RS-485 bus:
   1. Go to **Diagnostics → Serial Recording** and start the recording.
   2. Make the problem occur, and write down the time.
   3. Stop the recording.

   The `.cap` file contains all bytes on the bus at all log levels. If the log and the
   equipment do not agree, use the capture as the correct record.

6. **Find the cause of a slow app.** The Tracy profiler shows where the time goes:
   1. In the **Network** panel, turn on **Show disabled ports**, and type `8086` next to
      `8086/tcp`.
   2. In the web UI, turn on **Settings → Profiling → Tracy profiler**.
   3. Connect the Tracy program (version 0.15.1) on your computer to the address of Home
      Assistant.
   4. Turn the setting off after use, and remove the port.

   **Warning:** Tracy has no password. While the setting is on and the port is open, other
   devices on your network can read data of the app.

When you report a problem, attach the capture and the applicable part of the log file.
Tell us what you did, and at what time.

## Notes

- This add-on has no Matter bridge. For Matter, install **Aqualink Matter Bridge (Edge)** from
  the same repository. It operates with the two channels of this add-on.
- For the serial wiring, and for all options and topics, see the
  [project documentation](https://github.com/iainchesworthlabs/aqualink-automate/tree/main/docs).
