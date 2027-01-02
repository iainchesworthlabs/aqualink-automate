# Home Assistant companion package

This package has Home Assistant content for Aqualink Automate:

- a pool dashboard
- **blueprints** for alerts and for automations that correct a problem
- a **helpers package** that the blueprints and the dashboard use.

The files are in the repository in
[`homeassistant/companion/`](https://github.com/iainchesworthlabs/aqualink-automate/tree/main/homeassistant/companion).
Each release also has them as `aqualink-automate-homeassistant-companion-<version>.zip`.

**Before you start:** Enable MQTT and Home Assistant discovery with
`--mqtt --home-assistant` (see [MQTT & Home Assistant](mqtt-home-assistant.md)). The
[Home Assistant add-on](homeassistant-addon.md) enables discovery by default. Home
Assistant then shows an **aqualink-automate** device in Settings → Devices & Services →
MQTT.

!!! note "Entity ids are the same on each installation"
    Home Assistant makes entity ids from the name of the discovery device. This name is
    always `aqualink-automate`. Ids such as `sensor.aqualink_automate_pool_temperature`
    are thus **the same on each installation**, and you do not change them. Only the
    devices of your panel have different ids (pumps, aux circuits, chlorinator,
    heaters), because these ids use your panel labels. You select those devices in the
    blueprint inputs, or replace the placeholders.

## Blueprints

All the alert blueprints have these functions:

- They have a minimum time between notifications.
- They ignore sensors that are `unknown` or `unavailable`.
- Their messages tell you what to do.
- They do not send notifications in the quiet hours that you set in the helpers package.
  The freeze advisory is an exception.

To use a blueprint:

1. Click its import button below. Home Assistant gets the blueprint from the `main` branch
   of this repository. To get later corrections, import it again.
2. Make an automation from it in **Settings → Automations & scenes → Blueprints**.

| Blueprint | What it does |
|---|---|
| **Salt level low** | Sends a notification when the salt is below the target. The message tells you approximately **how many kg of salt to add**, calculated from the ppm value and your pool volume. |
| **Equipment problem** | Sends a notification when one of the thirteen problem sensors is on (chlorinator fault or warning, heater fault, spa not warming, salt low, service mode, timeout mode, serial comms loss, stale temperatures, device does not respond, commands paused, panel clock wrong, iAqualink stuck). It can also tell you when the problem stops. |
| **App offline** | Sends a notification when the app does not publish data for a specified time (for example, after an app, broker, or host failure). It can also tell you when the app is online again. |
| **Pump runtime shortfall** | Compares the filtration hours with your target each day. It sends a message, or (optional) starts the pump again and tells you if the pump came on. |
| **Chlorinator self-heal** | Starts the chlorinator again if the pump operates in your specified hours but the chlorinator is off. The notification tells you if the chlorinator came on. You can set it to operate only when the ORP is low. |
| **Swim ready** | Sends a "pool is ready" message when the water is warmer than your swim temperature. |
| **Freeze advisory** | Sends a message when the air temperature is near freezing. It ignores the quiet hours. |
| **Spa ready** | Sends a "spa is ready" message when the spa gets to its setpoint. It uses the *Spa readiness* helper sensor below. |
| **Activity scene auto-off** | Works with the *Activity scene* script below. When the timer of the scene stops, it sets all the devices of the scene to off. |

[Import: Salt level low](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Fsalt-level-low.yaml){ .md-button }
[Import: Equipment problem](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Fequipment-problem.yaml){ .md-button }
[Import: App offline](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Fapp-offline.yaml){ .md-button }
[Import: Pump runtime shortfall](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Fpump-runtime-shortfall.yaml){ .md-button }
[Import: Chlorinator self-heal](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Fchlorinator-self-heal.yaml){ .md-button }
[Import: Swim ready](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Fswim-ready.yaml){ .md-button }
[Import: Freeze advisory](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Ffreeze-advisory.yaml){ .md-button }
[Import: Spa ready](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Fspa-ready.yaml){ .md-button }
[Import: Activity scene auto-off](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fautomation%2Faqualink-automate%2Factivity-scene-autooff.yaml){ .md-button }

If you do not use My Home Assistant, copy the files from
`homeassistant/companion/blueprints/automation/aqualink-automate/` to
`<config>/blueprints/automation/aqualink-automate/`. Then reload the automations.

### Script blueprint: activity scene

**Activity scene** is a *script* blueprint. It starts and stops a scene (for example, swim
or spa) for the switches that you select. It can also have a timer, and lights that come
on only when it is dark.

1. Make one script for each activity in **Settings → Automations & scenes → Blueprints**.
   Each script needs an `input_boolean` helper that keeps the status of the activity.
2. Set the tap action of a dashboard tile to the script. A tap then starts or stops the
   scene. The hold action can call the same script with `turn_off`, to always stop it.
3. If the script uses a timer, also make an **Activity scene auto-off** automation (see
   above). Select the same timer and script in it.

If a switch of the scene is not available, the scene does not start, and Home Assistant shows
a notification with its id. When the scene stops, the script waits for a maximum of two
minutes until all its switches are off. If one stays on, the `input_boolean` also stays on,
and you get a notification.

[Import: Activity scene (script)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fraw.githubusercontent.com%2Fiainchesworthlabs%2Faqualink-automate%2Fmain%2Fhomeassistant%2Fcompanion%2Fblueprints%2Fscript%2Faqualink-automate%2Factivity-scene.yaml){ .md-button }

If you do not use My Home Assistant, copy the file from
`homeassistant/companion/blueprints/script/aqualink-automate/` to
`<config>/blueprints/script/aqualink-automate/`. Then reload the scripts.

## Helpers package

[`packages/aqualink_automate.yaml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/homeassistant/companion/packages/aqualink_automate.yaml)
has the helpers that the blueprints and the dashboard use:

- `input_datetime.aqualink_quiet_hours_start` / `_end` — the hours
  without notifications. Set them in Settings → Devices & Services → Helpers. The period
  can include midnight.
- `input_number.aqualink_pool_volume`, `input_number.aqualink_target_salt_ppm`,
  `input_number.aqualink_pump_runtime_target` — the pool volume
  (litres), the target salt level, and the daily filtration target.
- `sensor.aqualink_salt_to_add` — the kilograms of salt that are necessary to get to the target
  (`deficit_ppm × volume_L ÷ 1 000 000`).
- `sensor.aqualink_pool_temperature_delta_today` — the increase in the water
  temperature since midnight. A second sensor keeps the midnight value after a restart.
- `sensor.aqualink_spa_readiness` — `Off` / `Warming Up` / `Ready`, with the
  attributes `current_temperature`, `target_temperature`, and `percent_ready`. The
  percentage starts from the temperature at the time when the spa mode came on. The
  **Spa ready** blueprint uses this sensor.
- `history_stats` examples that count the hours of the pump and the heater. They are
  comments in the file. Remove the comment marks and type the ids of your devices.

To install the package:

1. Enable [packages](https://www.home-assistant.io/docs/configuration/packages/) in
   `configuration.yaml` (see the example).
2. Copy the file to `<config>/packages/`.
3. Restart Home Assistant.

```yaml
homeassistant:
  packages: !include_dir_named packages
```

The blueprints use these helpers by default. The "Salt to add" and "Warmed today" tiles
show on the dashboard after you install the package. The package is optional. Without it,
select different entities in the blueprints.

## Dashboard

[`dashboards/aqualink-pool.yaml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/homeassistant/companion/dashboards/aqualink-pool.yaml)
is a pool dashboard with two views (Overview and Trends). It uses **only standard cards**,
so HACS is not necessary. It shows the water temperatures, setpoints, chemistry, alerts,
and history graphs. On dual-body systems, it also changes between the pool and the spa. If
your system does not publish an entity (for example, spa entities on a pool-only panel),
the dashboard hides its card.

If the dashboard cannot get its data, a message at the top tells you the reason: the app is
offline, the controller sends no data, or the entity ids have a
[suffix](#entities-with-a-suffix).

To install the dashboard:

1. Go to **Settings → Dashboards → Add dashboard → Start from scratch**.
2. Open the new dashboard and start the edit mode.
3. In the three-dot menu, open the **Raw configuration editor**.
4. Replace the content with the content of the file.
5. Add the switches of your panel to the *Equipment* section. The section shows their ids,
   and the file has examples.

As an alternative, use the file as a [YAML-mode dashboard](https://www.home-assistant.io/dashboards/dashboards-and-views/).

### Showcase dashboard (optional, needs HACS)

[`dashboards/aqualink-pool-showcase.yaml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/homeassistant/companion/dashboards/aqualink-pool-showcase.yaml)
is an alternative dashboard that uses custom cards from HACS:
[button-card](https://github.com/custom-cards/button-card),
[card-mod](https://github.com/thomasloven/lovelace-card-mod),
[layout-card](https://github.com/thomasloven/lovelace-layout-card),
[lovelace-mushroom](https://github.com/piitaya/lovelace-mushroom), and
[bar-card](https://github.com/custom-cards/bar-card). First
install these five cards with HACS. Then do the installation steps above. The file has
examples for your own equipment and your *Activity scene* scripts.

## Add-on auto-install (optional)

The [Home Assistant add-on](homeassistant-addon.md) can install the files for you.
Enable its **`install_companion_package`** option, which is off by default. This option
uses read and write access to the configuration directory of Home Assistant. At each start,
the add-on copies:

- the blueprints to `<config>/blueprints/`. You can use them immediately.
- the helpers package and the dashboards to `<config>/aqualink-automate/`. They have no effect
  until you add them to `configuration.yaml`.

To use the helpers package and the dashboard, add these lines to `configuration.yaml`. Then
restart Home Assistant. If the file already has a `homeassistant:` or `lovelace:` section, add
the lines to that section.

```yaml
homeassistant:
  packages:
    aqualink_automate: !include aqualink-automate/packages/aqualink_automate.yaml

lovelace:
  dashboards:
    aqualink-pool:
      mode: yaml
      title: Pool
      icon: mdi:pool
      filename: aqualink-automate/dashboards/aqualink-pool.yaml
```

If you already use `packages: !include_dir_named packages`, do not change that line. Copy the
package file to that folder.

The files thus change with each update of the add-on. The add-on replaces them at each start,
so do not edit them there. To add your equipment to a dashboard, copy its file to a different
folder, and use that copy.

## Customisation notes

- **Fahrenheit panels**: Home Assistant changes the temperature *sensors* to your unit
  system automatically. In the blueprints, type the temperature limits in **your display
  unit** (°F).
- **Renamed entities**: if you changed the names of the entities, select your entities in the
  blueprints. Also change the names in the dashboard and the package.
- **Multiple installs**: Home Assistant adds `_2` to the entity ids of a second
  installation. Make a second copy of the content, and use those ids in it.
- The list of all the fixed entity ids is
  [`entity-manifest.json`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/homeassistant/companion/entity-manifest.json)
  in a format that software can read. Automatic tests keep it correct for each release.

## Entities with a suffix

If you installed the app again, the entity ids can have a suffix, for example
`sensor.aqualink_automate_pool_temperature_2`. An old device then had the usual ids when Home
Assistant made the new ones. Home Assistant keeps the suffix, also after you delete the old
device. The dashboard, the helpers package, and the blueprints do not find these entities, and
some alerts then send no message.

**Warning:** When you correct the ids, each script, automation, and dashboard that uses the
usual ids starts to operate again. It can then switch your pump, heaters, and lights. First
examine what they do.

1. Make a backup of Home Assistant.
2. Go to **Settings → Devices & Services → MQTT**. If there are two **aqualink-automate**
   devices, open the one that has no data, and delete it.
3. Search your scripts, automations, and dashboards for `aqualink_automate`. Make sure that
   you want each action that they do.
4. Open the **aqualink-automate** device. In its three-dot menu, select **Recreate entity
   IDs**, and confirm the list of new ids.
5. If a script, automation, or dashboard used the ids with the suffix, correct it.

To prevent this at the next installation, keep the device ID. See
[Device ID and reinstalls](mqtt-home-assistant.md#device-id-and-reinstalls).

## Getting the files

- **Your running instance** — the app supplies the files at `/homeassistant/` on its web port
  (on the add-on, through ingress). These files agree with the version that you use:
    - `/homeassistant/blueprints/automation/aqualink-automate/<name>.yaml` — the nine automation blueprints
    - `/homeassistant/blueprints/script/aqualink-automate/activity-scene.yaml` — the script blueprint
    - `/homeassistant/packages/aqualink_automate.yaml` — the helpers package
    - `/homeassistant/dashboards/aqualink-pool.yaml`, `/homeassistant/dashboards/aqualink-pool-showcase.yaml` — the two dashboards
    - `/homeassistant/entity-manifest.json`, `/homeassistant/README.md`

    Use this method if Home Assistant has no internet connection. Download the files, then
    copy them to the raw configuration editor or the `blueprints/automation/` folder.
- **Repository** (tracks `main`): [`homeassistant/companion/`](https://github.com/iainchesworthlabs/aqualink-automate/tree/main/homeassistant/companion)
- **Release bundle** (for one version, with a GPG signature and an attestation): `aqualink-automate-homeassistant-companion-<version>.zip` on
  the [releases page](https://github.com/iainchesworthlabs/aqualink-automate/releases) —
  see [Security](SECURITY.md#verifying-build-authenticity) to verify the signature.
