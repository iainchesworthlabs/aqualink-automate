# Changelog

## 0.18.0-rc.11

This is a release candidate. The values of your options do not change.

**Added:**

- **You can upgrade an Arzopa wall panel from the web interface**, with the new card **Wall panels** in Settings.
- **A new alert, `heater_fault`, tells you when a heater or heat pump on the RS-485 bus reports a fault.** Home Assistant gets the new problem sensor **Heater Fault**.

**Fixed:**

- **A filtration run keeps the pump off if you switched it off while a heater cooled down**, also at a OneTouch and in the iAqualink app.
- **The app does not send a reply to the panel if the computer stopped the app for too long.** The panel polls again, so the app answers the next message.
- **The Matter bridge can now give the chlorinator to home apps.** It is off by default. Turn it on in **Settings → Smart Home (Matter)**.
- **The spa heater no longer shows 0° in Apple Home after a restart.**
- **Settings warns you when MQTT and Matter both send the devices to Home Assistant.**
- **The app shows the new second pool set point at once.**
- **Diagnostics shows the relays of a remote power centre from the start.**

## 0.18.0-rc.10

This is a release candidate. The values of your options do not change.

**Fixed:**

- **The Diagnostics page no longer blocks a slow device**, such as a wall panel. The app sends the statistics at most once in a second.
- **Diagnostics shows all devices on the bus, with the correct names** and the values that the app decodes.
- **The log shows the MQTT and Matter settings only when the app starts.**

**Changed:**

- **The warning about a slow message shows if the app or the computer caused the delay.**

## 0.18.0-rc.9

This is a release candidate. The values of your options do not change. There is one new network port, `8086/tcp` for the Tracy profiler, and it is closed by default.

**Added:**

- **The Tracy profiler, to find the cause of a slow app.** You can turn it on and off in **Settings → Profiling**. It is off by default. It has no password, so use it only on a network that you trust. The Documentation tab gives the steps.
- **Optional sensors for Apple Home and other Matter apps**: freeze protection, pool problem, service mode and heater cooldown. They are new and off by default.
- **Change the freeze protection set point**, and the second pool set point on panels with one body of water. This is new and off by default: turn on "Panel set point changes" in **Settings → Panel features**.

**Changed:**

- **"Freeze Protect Temperature" and "Pool Setpoint 2" are now diagnostic entities without long-term statistics**, because they are settings and not measured temperatures. Home Assistant can show a message about their old statistics. You can delete those statistics.

**Fixed:**

- **The app uses less CPU for each message from the controller.**
- **Correct set points on panels with only a pool.** The quick set point command changed the second set point and not the first one.

## 0.18.0-rc.8

This is a release candidate. The values of your options do not change.

**Fixed:**

- **After an update, the page no longer uses the scripts of the old version**, also behind a reverse proxy that tells the browser to keep scripts for hours. You do not have to press **Ctrl+F5** after an update.
- **An open page loads the new version after an update of the app**, when nobody has used it for one minute.
- **The app refuses a number that is too large in a schedule or a setting.** Before, a very large history retention could delete older history.

**Changed:**

- **The timeline shows more clearly which part of an overnight program you see.**

## 0.18.0-rc.7

This is a release candidate. The values of your options do not change.

**Fixed:**

- **The Schedules page no longer stays locked during a read of the controller programs**, if the panel starts its session again after it sends the list of programs.
- **A read of the controller programs soon after a restart of the app no longer waits 30 seconds and then fails.**
- **The timeline shows a program that continues after midnight correctly.**

**Changed:**

- **The Schedules page shows on which days each schedule operates.**
- **The app changes controller programs through the OneTouch menus if the fast touch panel is not reliable.**

## 0.18.0-rc.6

This is a release candidate. The values of your options do not change.

**`jandy_faster_commands` with the value `auto` does more now.** If there is a real iAqualink and the panel has REV T or later, the app adds one more AqualinkTouch panel. The real iAqualink stays online. To prevent this, set the option to `off`.

**Added:**

- **Filtration runs.** The app can switch the filter pump on again if the panel stops it before the end of its program. This is new and off by default. Select it for the program on the Schedules page. The app scheduler must be on.
- **The Schedules page tells you when a pool heater program overlaps the program of the filter pump**, because the panel can then stop the pump early.
- **The setup of the Arzopa wall panel is in all nine languages.**

**Changed:**

- **A change of the chlorinator output is faster beside a real iAqualink**, on a panel with REV T or later.

**Fixed:**

- **The panel is no longer slow for some seconds after a change of the chlorinator output.**
- **The chlorinator output on the screen no longer changes between the old and the new value after a command.**

## 0.18.0-rc.5

This is a release candidate. No option that you use now changes its value.

**Look at your schedules if two auxiliaries have the same name.** A schedule for such a name does not run until you edit it and select the device.

**Fixed:**

- **A schedule identifies its device by the id, not by the name.** Two auxiliaries with the same name are no longer mixed up in schedules, MQTT commands and changes of the Spa Switch buttons.
- **If the app starts while the panel is in service mode or timeout mode, it reads the menus and the programs when the mode ends.**
- **HTTPS and MQTT client certificates with a chain** are sent complete, so a `fullchain.pem` works.
- **No false warning about missing auxiliaries after a start.**
- **The app shows the auxiliaries of the remote power centers C and D.**

**Added:**

- **The app can set the level of a dimmer, the colour of a light and the pattern of a laminar pulse controller.** These are new and off by default: see the card **Panel features** on the Settings page.
- **The app can change the settings of a Jandy ChemLink.** This is new and off by default, on the same card.
- **You can change the order of the equipment in Quick Controls**, in **Settings → Quick Controls**.
- **A new alert tells you when the panel still shows service mode to the iAqualink** after service mode ended.

**Changed:**

- **Fewer queries on a network link** when a real iAqualink is quiet.
- **The Schedules page shows when the app reads the controller programs.**

## 0.18.0-rc.4

This is a release candidate. It also contains all the changes of 0.18.0-rc.3, which was not published. No option that you use now changes its value.

**Fixed:**

- **The app no longer puts a real iAqualink offline.** With `auto`, `jandy_faster_commands` now stays off beside a real iAqualink. If you set it to `off` because of this fault, you can set it to `auto` again. If the iAqualink stays offline, turn its power off and on.
- **A pool and a spa with separate equipment (Jandy "Dual" models) show and operate at the same time.** Quick Controls starts and stops only the spa pump.
- **In Fahrenheit, the + and - buttons change a target temperature by 1 °F.**
- **The app reads more of the messages of heaters, chillers, dimmers and the Spa Link correctly.**
- **Diagnostics shows the screen of the emulated AqualinkTouch.**

**Added:**

- **Direct access can use `https`**, with a certificate from the `/ssl` folder of Home Assistant. Set **Use https for direct access** to on. It is off by default.
- **The Arzopa wall panel can use `https` with a certificate from your own authority**, after you compare its fingerprint.
- **The app shows the settings of a Jandy ChemLink**, for example the targets for ORP and pH. It does not change them.

## 0.18.0-rc.3

This is a release candidate. No option that you use now changes its value. The two new options start at the present behaviour.

**Added:**

- **You can select MQTT or Matter for Home Assistant.** The new option *Connection to Home Assistant* selects `mqtt` (the default) or `matter`, which needs no broker. The Matter bridge add-on now operates with the stable and the Edge add-on.
- **Direct access on the local network.** This new option opens the web UI at port 8099, for a wall panel or a reverse proxy. It is off by default.
- **A wall panel does not need a password.** Select **Connect a wall panel** on the panel, and approve its code in **Administration → Kiosk**. The panel gets the access of the group that you select.
- **The photo frame panel has its setup in Settings**, and says why it cannot connect to the app.

**Changed:**

- **The simple screen has a new name, Quick Controls.** It shows clearly if the pool or the spa is in use.
- **The add-on no longer tells you to use `listen_only` on a network serial link.** A network serial link can deliver a reply late, and the app holds back the replies that it detects as late. The option stays available.

**Fixed:**

- **A person without administrator access can use Quick Controls before its first setup.**
- **Administration explains that the login is off**, in place of an error.
- **The sign-in window scrolls on a low screen.**

## 0.18.0-rc.2

**Read this before you start this version.** This is a release candidate. The app now turns on the features that the revision of your panel has. If `serial_protocol` is `rfc2217` or `rawtcp`, turn on `listen_only` before the first start. Allow control only when you are at the panel and can see the equipment.

**Changed:**

- **The faster commands, the change notices, the correction of the panel clock and the changes of the Spa Link buttons are now on by default**, if your panel has the necessary revision. They stay off if the panel is too old, or while `listen_only` is on.
- **Three options have new names and new values.** `jandy_faster_commands`, `jandy_panel_clock` and `jandy_spa_link_buttons` replace `jandy_fast_commands`, `jandy_correct_panel_clock` and `jandy_spa_link_editing`. All three start at `auto`. To keep a feature off, set its new option to `off`.
- **After a quick restart, the app knows the panel model approximately 45 seconds sooner.**
- **The app asks the panel if service mode or timeout mode is still on**, one time each second while the panel is in one of these modes.

**Added:**

- **You can select the features of your panel in Settings.** If the revision of your panel is too old for a feature, you can still turn it on after you accept that it can fail.
- **The photo frame panel shows the logo and the version while it starts.**

**Corrected:**

- **Service mode stays on until the panel ends it.** Before, the app showed the message about service mode again and again, and accepted commands for some seconds each time.
- **The app tells you when a network serial adapter has the wrong settings** (`serial_protocol: rfc2217`). It also sends the settings only after the adapter agrees.
- **The log no longer shows a warning for each command when the app does not emulate the Serial Adapter.**

For the full list, see the [changelog](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md).

## 0.18.0-rc.1

**Read this before you start this version.** This is a release candidate. We used the app to control an RS-8 Combo panel (REV T) through a network serial link. The panel confirmed the commands for the light, the relays, the temperature set points, the chlorinator level and its own programs. If `serial_protocol` is `rfc2217` or `rawtcp`, turn on `listen_only` before the first start. Allow control only when you are at the panel and can see the equipment.

**Corrected:**

- **Messages that contain the byte 0xFF are no longer damaged with `serial_protocol: rfc2217`.** Before, the panel could refuse them. This affected only the test feature `jandy_fast_commands`.
- **`jandy_fast_commands` no longer sets the chlorinator to 0% by mistake.** In 0.18.0-beta.5, leave it at `off`.
- **A new chlorinator level is confirmed when the filter pump is off.**
- **The app reads the controller programs also when some equipment has no program**, and when all the auxiliaries have their own names.
- **The app can complete a change of the Spa Link buttons** (`jandy_spa_link_editing`).
- **Some equipment no longer shows two times**, for example a relay with the name "Booster Pump".
- **The Temperature Stale alert no longer starts each time the filter pump starts.**

**Added:**

- **The app knows that the panel starts the filter pump to measure the water temperature.** The new sensor "Panel Activity" shows this.
- **The simple screen can turn on more equipment with the spa.** You select it in **Settings**. Nothing is selected at first.
- **An SD card image makes an Arzopa P156W photo frame into a wall panel.**

The test features `jandy_fast_commands`, `jandy_correct_panel_clock` and `jandy_spa_link_editing` stay off by default.

For the full list, see the [changelog](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md).

## 0.18.0-beta.5

**Read this before you start this version.** We tested this version on an RS-8 Combo panel (REV T) through a network serial link. It listened, replied for 10 minutes, and showed the pool light correctly, and no equipment switched by itself. The tests used no commands for equipment or set points. If `serial_protocol` is `rfc2217` or `rawtcp`, turn on `listen_only` before the start. Allow control only when you are at the panel and can see the equipment.

**Corrected:**

- **On a network serial link, the app does not answer a panel message that reached it too late.** The panel can take a late answer as a button on a different device. The app cannot find each late message, so a USB adapter is still safer.
- **The Diagnostics page no longer sends requests without a pause.** In the versions before, keep that page closed while the app controls the pool.
- **The app no longer loses Pentair messages that arrive in parts.**

**Changed:**

- **Pages open faster on a slow display.**
- **A house icon in the top bar opens the simple screen.** Its buttons send real commands.

**Added:**

- **Test feature, off by default:** `jandy_spa_link_editing` lets you change what the buttons of a Spa Link do.

The test features `jandy_fast_commands` and `jandy_correct_panel_clock` stay off by default.

For the full list, see the [changelog](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md).

## 0.18.0-beta.4

**Read this before you start this version.** It corrects defects that we found when we tested 0.18.0-beta.3 on a real panel. On an RS-8 Combo panel (REV T), it then showed Service mode and Timeout mode correctly. The tests used no commands for equipment or set points. If `serial_protocol` is `rfc2217` or `rawtcp`, turn on `listen_only` before the start. Allow control only when you are at the panel and can see the equipment.

**Corrected:**

- **The app no longer loses messages from a network serial link.** Because of this, it did not show Service mode or Timeout mode.
- **The app now stops its routine Serial Adapter queries on a network serial link.** The limit in the versions before did not operate.
- **The app sends no temperature set point before it knows if the panel uses Celsius or Fahrenheit.** Before, a panel set to Celsius could get an incorrect value.
- **Menu rows are no longer shown as the model of the panel.**

**Added:**

- **The app knows that the panel lets a heater cool down.** The panel then keeps the pump on for some minutes after you turn it off. The new sensor "Heater Cooldown" shows this. If the first command was lost and `jandy_device_type` is `onetouch`, the app cannot repeat it for up to 15 minutes. Use the OneTouch then.
- **New readings:** freeze protection, OneTouch buttons, cooling by a heat pump, Infinite lights, and auxiliaries on remote power centers.

The test features `jandy_fast_commands` and `jandy_correct_panel_clock` stay off by default.

For the full list, see the [changelog](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md).

## 0.18.0-beta.3

**Read this before you start this version.** We tested it on an RS-8 Combo panel (REV T). It listened, and replied for 10 minutes with no late reply. The tests used no commands for equipment or set points. The control functions are new. If `serial_protocol` is `rfc2217` or `rawtcp`, turn on `listen_only` before the start. The app then sends nothing to the panel. Allow control only when you are at the panel and can see the equipment. This version contains the safety changes of 0.18.0-beta.2.

**Examine these items:**

- **The add-on now uses your time zone.** Before, it operated in UTC. If you changed the times of the app's schedules to agree with UTC, change them back.
- **The simple screen sends real commands.** Its buttons operate the spa, the heater, the lights and the jets. There is no option to disable it.

**Added:**

- **A simple screen for people who only want to use the pool or the spa.** Open it from **Settings**.
- **Alerts for a wrong panel clock and for Timeout mode.** Each has a sensor in Home Assistant.
- **A banner shows when the values are old**, because the connection to the server stopped.
- **Test features, off by default.** `jandy_fast_commands` sends some commands faster beside a real iAqualink. `jandy_correct_panel_clock` corrects the clock of the panel. Do not use them on a slow network link.

**Changed:**

- **The app shows changes sooner and does commands faster.** This is on for all users. If a state in the app is different from the panel, please report it.
- **Energy use works without the history database.** Enter the rated watts of a device to see it.
- **The dashboard uses the space better on tablets and wall displays, and opens faster.**

**Corrected:**

- **Commands through the OneTouch menus are no longer slow or refused at random.**
- **An open page shows Service mode and Timeout mode immediately.**
- **The minus button decreases the temperature set point again.**
- **Jandy ePump and ChemLink readings are decoded correctly.** If you have this equipment, please report if the values are correct.

For the full list, see the [changelog](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md).

## 0.18.0-beta.2

**Read this if `serial_protocol` is `rfc2217` or `rawtcp`.** On a slow network link, a message from the app can reach the panel too late. The panel can take it as a button on a keypad or a spa remote, and switch equipment that nobody selected. This version makes that less likely, but cannot fully prevent it. A USB adapter is safer. To send nothing to the panel, turn on the new option `listen_only`.

**Changed:**

- **The app stops when its messages reach the panel too late.** It cancels the commands that wait, and sends no commands for at least one minute. The new sensor "Replies Paused" shows this.
- **The app sends fewer messages on a network link.** It can need approximately 20 seconds to show a change that you make at the panel. To send the messages again, turn on `jandy_allow_network_queries`.
- **The app sends no commands while the panel is in service mode or timeout mode.**
- **If there is a real iAqualink on the bus, the app stops the one that it emulates.** The OneTouch and Serial Adapter that it emulates continue.
- **`install_companion_package` also installs the helpers package and the dashboards.**

**Corrected:**

- **The app selects the correct item in the OneTouch menus.** It examines the screen again immediately before it presses a key. If an item is missing, it presses nothing.
- **Circuits with the same label have separate switches in Home Assistant.** The circuit with the lowest number keeps its entity. The others get the circuit name, for example **Swim Jet (Aux3)**.
- **The app shows no energy cost if you did not set a tariff.** Before, the cost was 0.
- **The app no longer shows the solar heat setting as an "Extra Aux" switch.**

To add your pool equipment to Apple Home or a different Matter app, install the new add-on **Aqualink Matter Bridge (Edge)**.

For the full list, see the [changelog](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md).

## 0.18.0-beta.1

**Before you update, examine these items:**

- **Automations that control pool equipment.** Before, the app rejected all commands from Home Assistant. Automations that had no effect now control the equipment.
- **Automations that use the Uptime entity as a number.** The entity is now the time when the app started.
- **Automations that use the state of a pool entity.** The entities now become unavailable when the pool controller does not send data. Before, they kept their last values.

**New:**

- **Home Assistant shows a thermostat for the pool and for the spa.** The existing setpoint and heater entities stay.
- **The app reads, creates, edits, and deletes the programs of the pool controller.** Use the Schedules page. A OneTouch gives only the first program of each equipment item. The app refuses to change a program if the panel has more than one item with that name.
- **The app shows if the panel applied a command.** If the panel does not confirm a change, the dashboard shows "Not confirmed".
- **App schedules can do more.** They can start one time on a date, or at sunrise or sunset. They can have temperature and salt conditions, and do more than one action in sequence.
- **Alerts have a history, and can go to a phone.** There is also an alert for one device that does not respond.
- **The app calculates the approximate electricity use and cost.** Type the power of each device in Settings.
- **You can make and restore a backup in the web UI.** This requires `enable_auth`.
- **New options:** `home_assistant_sign_in` signs people in with their Home Assistant user. `ha_child_devices` shows the pool, the spa, and each chlorinator as separate devices. `ha_device_id` keeps your entities when you install the add-on again.

**Corrected:**

- **Switches and other controls in Home Assistant now operate.** The app rejected all commands from Home Assistant.
- **The app connects again when the serial connection stops or sends no data.** You do not have to restart the add-on. It also starts without a connection to the controller.
- **Temperatures from an iAqualink interface are correct** for Fahrenheit panels, and for panels without all the heaters.
- **The app presses the correct keys in the OneTouch menus,** and no longer replies to the controller too late.

For the full list, see the [changelog](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md).

## 0.17.0-beta.2

- **The chlorinator target sliders work again right after you press Set.** The previous release froze both Pool and Spa sliders (and could leave them frozen for 45 seconds) while the panel applied a change, which looked like the target could no longer be changed. The sliders now stay usable; **Set** and **Boost** still wait for the panel, and give up sooner when the panel can't confirm (for example with the pump off).
- **A target changed at the panel or in iAqualink now shows up within seconds.** Before, the dashboard could keep showing the old target for up to five minutes until the next background check. The add-on now notices when the panel is running a different output than the target it shows and re-reads it straight away.
- **After a restart the dashboard remembers the last targets.** Instead of "target is not reported yet" until the add-on has re-read the panel, it shows the last known Pool and Spa targets, marked "Last known targets - waiting for the panel to confirm", and replaces them as soon as the panel confirms.
- **About now shows the licence and what the web UI includes from other projects.** The About page states the application's licence (GNU GPL v3) and copyright, and a new Licences section lists the fonts, scripts and icons the web UI bundles with their licences. The English text also uses British spelling ("centres", "catalogues") throughout.

## 0.17.0-beta.1

- **New diagnostics options: "Also write a log file" and "Log channel levels".** The Log tab only keeps a short window and its lines have no clock time. Turn on `log_to_file` to also get a rotating, timestamped JSON log (about 50 MB at most) in the add-on's config folder under `logs/` — browsable with Samba or the File editor and kept across restarts. `log_channels` raises just the areas you name (for example `devices=debug,navigation=debug`) instead of turning the whole add-on to debug, which floods the Log tab.
- **The dashboard's chlorinator target no longer goes stale.** After you (or the panel, or iAqualink) changed the chlorinator output, an open dashboard kept showing the old value and wouldn't let you set it back ("still 75%"), even though the change had gone through. The dashboard now updates as soon as the chlorinator changes, holds the controls while the panel applies a change (10-20 seconds), and shows "still being applied" right next to the button instead of only in a toast.
- **The filter pump now shows its real status.** In the add-on the pump showed no status at all (and read as off) while the panel listed it as running, because the restored equipment cache lost the pump's role and the status was silently dropped. The pump is now recognised, and an existing cache heals itself on the first start.
- **The salt reading no longer flips between 2900 and 4000 ppm.** A cell near its low-salt threshold produced short bursts of a different reading that made the salt value (and its graph and history) strobe; the value now only changes for a sustained shift.
- **Quieter Info log.** Routine web connections are logged at Debug, so the Log tab is mostly operational events.

## 0.16.0-beta.1

- **Lights now show up in MQTT and Home Assistant.** The separate colour-light controller (not the aux relay that switches it) publishes its own status sensor and mode, read-only — a light can't be actuated directly, so it no longer shows as a broken toggle either here or in the web UI.
- **A spa spillover on AUX 3 is recognised again (and AUX 1 is no longer mistaken for a cleaner).** The panel's S1 option DIP-switch byte was being read as a single flag instead of bit-by-bit, so the spillover rewrite never fired on any panel, while a spillover-only panel had its AUX 1 wrongly rewritten instead.
- **Shutting down can no longer abort the process on a failed diagnostic log.** A handful of destructors logged their own teardown unguarded; an out-of-memory or formatting failure there would abort instead of exiting cleanly.

## 0.15.0-beta.1

- **Force an auxiliary present or absent, overriding live detection.** The Settings page's Device Names card gains an "Other aux slots" tab, grouped by power centre, so you can manually correct a relay that never replies on the wire or undo a misdetected phantom — no equipment-cache editing required.
- **Clear every auto-detected auxiliary and re-run discovery** from a new Diagnostics "Auxiliary Discovery" card, for recovering from a bad detection state without a restart.
- **A repeated equipment command no longer fails with a false "Service Unavailable".** Setting the chlorinator output (or toggling a device, changing circulation/heater/setpoint mode) while an earlier command was still landing on the panel could report a hard failure even though the first command was still in flight and would go on to succeed. These now report a clear, transient "busy, retry shortly" instead.
- **A clearer warning when Home Assistant gets a new device identity.** If the add-on generates a fresh device ID (fresh install, host migration, or switching between the stable and edge channels), the log now explains that previous Aqualink entities are orphaned and how to remove them, instead of leaving you to work it out from stale "offline" entities.

## 0.14.0-beta.1

- **Chlorinator control on iAQ (AqualinkTouch) panels works again — and fast.** Commands were accepted unconditionally and fired a fixed sequence of button presses that could land on the wrong screen, so a percentage change could report success while the panel never received it. The app now walks to the chlorinator page verifying each step instead of guessing.
- **Pool and spa chlorinator outputs are now set independently.** Home Assistant gains a **Spa Output** number beside the existing setpoint (renamed **Pool Output**), and that control's value template no longer snaps back to 0 whenever the cell is idle.
- **Phantom auxiliaries no longer appear.** Auxiliary discovery is now bounded by the model the panel itself reports, so a single-power-centre panel no longer grows a full set of auxiliaries that don't exist. Existing phantom entries are cleaned up automatically.
- **Captures now land somewhere you can reach.** On-demand captures are written to the add-on's `app_config` map — browsable with the Samba or File editor add-ons — instead of inside the container, where they were lost on restart or update.
- **The SWG tile explains a 0% reading**, with a new **Output State** sensor (and **Target %**) so automations can tell "idle" from "off" or "broken" instead of guessing from the percentage.
- **Captures can be downloaded from the web UI's Diagnostics page** — no shell on the host needed.

## 0.13.0-beta.1

- **Repository moved.** The add-on now lives at `https://github.com/iainchesworthlabs/aqualink-automate` (was `iainchesworth/aqualink-automate`). If you added it as a custom repository, remove the old entry and add the new URL, then reinstall/update to keep receiving updates — the old repository will not publish further releases.
- **Home Assistant companion package.** A ready-to-use bundle for this integration — automation blueprints (activity scenes, spa readiness, and more), a script blueprint, a helpers package, and a pre-built dashboard. Enable the opt-in **Install companion package** option (off by default) to have it synced into Home Assistant's `blueprints/` folder automatically on every start/update, or install it manually from `/homeassistant/` on your running instance.

## 0.12.0-beta.9

- **The add-on now reaches "Running", and the Watchdog no longer kill-loops it.** The container health probe inherited from the app image still pointed at the app's default port `80`, but the add-on runs the app on `8099` (since 0.12.0-beta.6) — so the container never reported healthy: the add-on sat in "Starting" forever and, with **Watchdog** enabled, was restarted every ~80 seconds. The probe now targets the add-on's real port. If you disabled the Watchdog toggle to work around this, it is safe to turn back on.
- **Storage map renamed `addon_config` → `app_config`**, following the Supervisor's
  add-ons→apps rename (silences the "uses legacy map type 'addon_config'" deprecation
  warning logged on every store refresh). Same mount, same paths — but the new name
  needs Supervisor 2026.07.1 (2026-07-08) or newer; an older Supervisor will not list
  or update the add-on until it self-updates.

## 0.12.0-beta.8

- **Manual MQTT mode is configurable again.** The broker fields (`mqtt_host`, `mqtt_username`, `mqtt_password`) now appear in the options form — Home Assistant hides optional fields that carry no default, so `mqtt_mode: manual` previously had nowhere to enter the broker. An empty host in manual mode is now rejected with a clear message.
- **Jandy emulation defaults to `auto`.** `jandy_device_type` now defaults to `auto`, standing up the full default device set (OneTouch + IAQ + Serial Adapter) instead of a single OneTouch device (which suppressed IAQ status and Serial Adapter commands). Pick a specific type to restrict emulation to one device; `jandy_device_id` is now an optional per-type bus-address override (blank = the type's default, e.g. OneTouch → 0x41).

## 0.12.0-beta.7

- **Serial is one "Serial protocol" field.** Pick `usb`, `rfc2217`, or `rawtcp`, then enter the device path or `host:port`. Both fields are required, so Home Assistant always shows them (beta.6's optional field was hidden from the form). `plain` is dropped — it is the same transport as `rawtcp`.
- **Automatic device identity.** A stable, unique Home Assistant device id is generated on first start and stored under `/data`, so your equipment stays the same device across restarts and updates — nothing to configure.

## 0.12.0-beta.6

- **Serial is now one field.** `serial_port` takes either a device path (`/dev/serial/by-id/…`, or any non-standard path) or a network `host:port`, auto-detected — no more mode selector. This also fixes a "Device '' does not exist" error when saving.
- **MQTT TLS certificates.** New `mqtt_tls_skip_verify` and `mqtt_ca_cert` / `mqtt_client_cert` / `mqtt_client_key` options (filenames in Home Assistant's `/ssl` share).
- Direct-port and internal port moved from `80` to **`8099`**; the add-on gains a read-write `addon_config` mount.
- **Conformance with the current Home Assistant app schema:** modern `map` syntax, optional fields carry no default, and the image build uses `BUILD_VERSION` in the Dockerfile (dropped the deprecated `build.yaml`).

## 0.12.0-beta.5

- Initial Home Assistant add-on (Phase 1: headless + MQTT).
- Wraps the published `ghcr.io/iainchesworthlabs/aqualink-automate` image (`aarch64` +
  `amd64`).
- USB-RS485 (device picker via `uart`) and serial-over-ethernet transports.
- Zero-config MQTT: auto-discovers the Home Assistant broker via the Supervisor
  services API, with Home Assistant MQTT discovery on by default.
- Web UI via Home Assistant ingress (sidebar, behind HA login, not LAN-exposed),
  with an opt-in direct LAN port in the Network panel.
- App auth, history, and scheduler default off (defer to HA login / Recorder /
  automations); each is an opt-in toggle. `log_level` surfaced.
- Installs from a **prebuilt per-arch image** (`homeassistant-{arch}`) published by
  CI — a quick download, no on-device build.
- Localised options form: every setting has a friendly label and help text
  (`translations/en.yaml`).
- Two channels: **Aqualink Automate** (stable) and **Aqualink Automate (Edge)**
  (beta, tracks the newest prerelease).
- Liveness watchdog: Home Assistant restarts the add-on if the app stops answering
  its `/api/health` probe (e.g. a hung poll loop).
- Optional **Require web UI login** (`enable_auth`) — protects the UI when you publish
  the direct LAN port; bootstraps an admin on first enable.
- Add-on icon + logo (the app's water-drop mark).
