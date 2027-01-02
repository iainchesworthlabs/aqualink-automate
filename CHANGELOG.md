# Changelog

*For end users tracking what has shipped. How releases and version numbers are cut lives in [docs/releasing.md](docs/releasing.md); the project overview is in [README.md](README.md).*

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

See [docs/releasing.md](docs/releasing.md) for how releases and version numbers are cut.

## [0.18.0-rc.11] - 2027-01-02

### Added

- **You can upgrade an Arzopa wall panel from the web interface.** The new card **Wall panels** in Settings shows the version of each panel, and tells you if it is older than the app. One button installs the version of the app on the panel.

- **You can upgrade the Arzopa wall panel on its setup page.** The panel looks for a new version once each day, and installs it when you touch **Install the new version**. You can also go back to the previous version. Without an internet connection, open port 8081 of the panel in the browser of a computer and select the file.

- **The Arzopa wall panel can recover from a system that does not start.** After three starts without a dashboard or a setup page, it changes to the other system on the card. An upgrade that stops before its end can never start.

- **The Arzopa wall panel has a touch test and a more accurate calibration.** On the setup page, **Touch screen** shows each touch that the panel feels, and if it came from your finger. The calibration now uses six crosses, and the panel keeps the calibration from before if the new one is not successful.

- **A new alert, `heater_fault`, tells you when a heater or heat pump on the RS-485 bus reports a fault.** It shows the names of the faults in the alerts menu and above the heaters on the dashboard. The alert also goes to the alert webhook, MQTT, Home Assistant, and the optional Pool Problem sensor in Matter. Before, the fault was only in the Detailed view and in MQTT.

### Fixed

- **A filtration run keeps the pump off if you switched it off while a heater cooled down.** Before, this was true only for a switch in the app. Now it is also true at a OneTouch and in the iAqualink app: the panel then shows "Pump will remain on during heater cool down.", and the app reads that message.

- **The app does not send a reply to the panel if the computer stopped the app for too long.** If the reply is ready more than 20 ms after the message, the panel can take it as the reply of a different device, and possibly as a button. The panel polls again, so the app answers the next message. This can occur on a busy computer or virtual machine.

- **The Matter bridge can now give the chlorinator to home apps.** It has controls for its output, its spa output and boost. Before, a real chlorinator never reached the home app. It is off by default, because "turn everything off" in a home app can also stop the chlorine production. Turn it on in **Settings → Smart Home (Matter)**.

- **The spa heater no longer shows 0° in Apple Home after a restart.** The Matter bridge keeps the last water temperature that the panel measured.

- **Settings warns you when MQTT and Matter both send the devices to Home Assistant.** Before, the warning did not show.

- **The app shows the new second pool set point at once.** After a change through the fast touch panel, the panel had the new value, but the app continued to show the old one.

- **Diagnostics shows the relays of a remote power centre from the start.** Before, it showed that no relay was on until the app knew the auxiliaries of the power centre.

- **The Arzopa wall panel ignores touches that do not come from a finger.** Electrical noise, for example from a power adapter, could type letters that you did not touch. The panel now ignores very short touches and a second touch that comes together with your finger, and its keyboard types a letter when you release the key.

- **The Arzopa wall panel no longer fills its memory when the Tracy profiler is on.** Before, each request to the settings service kept some memory, so the panel could run out of it in less than one day.

## [0.18.0-rc.10] - 2027-01-02

### Changed

- **The warning about a slow message shows if the app or the computer caused the delay.** It now shows the processor time and the type of the message. Little processor time means that the computer did not run the app at that moment, for example because of other programs. Windows does not show the processor time.

- **The setup page of the Arzopa wall panel hides the Wi-Fi password.** It shows each new character for a moment, and a button shows or hides the complete password. The page for the Tracy profiler gives a clear warning that the panel starts again immediately, and the texts about Wi-Fi are shorter.

- **The Arzopa wall panel starts faster.** It does not wait for the network adapter and for a fixed time before it starts the dashboard. Also, the measurements for the Tracy profiler use much less processor time.

### Fixed

- **The Diagnostics page no longer blocks a slow device, such as the Arzopa wall panel.** The server sent all the statistics for each message on the bus, about 40 times a second, and the page drew its figures and its graph again each time. Now a client gets them at most once in a second. Before, such a device could stay on Diagnostics after a touch on the menu.

- **Diagnostics shows all devices on the bus, with the correct names.** The list of actual devices now includes equipment such as a chlorinator, a heater, a pump, a ChemLink or a light, with the values that the app decodes. The AqualinkTouch that the app emulates and an iAqualink had the same name, `IAQ`. Now each card has its own name.

- **The log shows the MQTT and Matter settings only when the app starts.** Before, the same lines also came each time a web page read the settings, which looked like a second start.

## [0.18.0-rc.9] - 2027-01-01

### Added

- **Each build now contains the Tracy profiler, and you can turn it on and off while the app operates.** If the app is slow, turn on **Settings → Profiling → Tracy profiler** and connect the Tracy program, to see where the time goes. It is off by default, and its port is then closed. It has no password, so turn it on only on a network that you trust. `--tracy true` turns it on at startup. A debug build has it on by default, only for the same machine. A replay no longer needs `--profiler`. For developers, the `*-diagnostic` presets are removed, because the setting replaces them.

- **The Arzopa wall panel works with the Tracy profiler.** To find the cause of a slow panel, turn on **Tracy profiler** on its setup page. It is off in a release, and then no port is open. It records touches, pictures, page loads, requests, and the load of each program and of the graphics chip. The panel also uses less processor time for its network check.

- **Optional sensors for Apple Home and other Matter apps.** In **Settings → Smart Home (Matter)** you can add open/closed sensors for the freeze protection, a pool problem, the service mode and the heater cooldown. They are new and off by default. pH, ORP and salt are not available there, because Matter has no sensor type for them.

- **Change the freeze protection set point and the second pool set point.** The System card of the Detailed view, the API and MQTT can change both, through the pages of the fast touch panel or the menus of a OneTouch. This is new and off by default: turn on "Panel set point changes" in **Settings → Panel features** (`--jandy-set-point-editing`). The second pool set point is only for panels with one body of water.

### Changed

- **The setup page of the Arzopa wall panel is easier to find and to use.** Quick Controls on the panel has a **Panel setup** button. The hold on the top left corner takes 2 seconds, and a bar shows the time. The page first tells you if the panel is connected, then shows all settings on one screen. It uses the light or dark mode of the dashboard.

- **The freeze protection set point is no longer a thermometer in Home Assistant.** "Freeze Protect Temperature" and "Pool Setpoint 2" are now diagnostic entities without long-term statistics, because they are settings of the panel and not measured temperatures. Bridges that pass Home Assistant sensors to Apple Home then do not show them as thermometers. The detailed view of the web UI shows both set points when the panel reports them.

### Fixed

- **The app uses less CPU for each message from the controller.** In a test with recorded data, CPU use decreased by about 25%. Before, the app built the text of many debug log messages and then discarded it, and searched all its devices again for each message.

- **Correct set points on panels with only a pool.** On a panel with one body of water, the quick set point command changed the second set point and not the first one. The app now uses the correct one, and it reads both set points and their heaters from the iAqualink status.

## [0.18.0-rc.8] - 2027-01-01

### Changed

- **The timeline shows more clearly which part of an overnight program you see.** The evening bar shows the start time with an arrow, and the morning bar shows an arrow with the end time. The word "now" no longer covers a time on the axis.

### Fixed

- **After an update, the page no longer uses the scripts of the old version.** Some reverse proxies tell the browser to keep scripts for hours. The page then showed the old version until you pressed **Ctrl+F5**. Each version now gives new addresses to its scripts.

- **An open page now loads the new version after an update of the app.** Before, a page that stayed open in Home Assistant continued to use the old version until you reloaded it. The page waits until nobody has used it for one minute.

- **The app refuses a number that is too large in a schedule or a setting.** Before, the API accepted some of these numbers and used a different value. For example, a history retention of 4,294,967,297 days became one day, and the app then deleted the older detailed history.

## [0.18.0-rc.7] - 2026-12-31

### Changed

- **The Schedules page shows on which days each schedule operates.** The list shows the week as seven circles, with words such as "Every day", "Weekdays" or "Fridays". The timeline shows the days for each row, and its bars have the full height of the row. On a phone, the times are above the bar. When you edit a controller program, you select the days with buttons.

- **The app changes controller programs through the OneTouch menus if the fast touch panel is not reliable.** Some panels start their session again while they show the programs, and a change then stops before it is complete. The app detects this and uses the OneTouch. It uses the fast touch panel again after a read that completes normally.

### Fixed

- **The Schedules page no longer stays locked during a read of the controller programs.** Some panels start their session again after they send the list of programs. The app then read the list again and again, for some minutes. The list is now the end of the read. If the panel does not send the list, the read fails after a small number of attempts.

- **A read of the controller programs no longer waits 30 seconds and then fails when you start it soon after a restart of the app.** The app gave the read to its fast touch panel before the controller used that panel, so nothing answered. The app now uses a different panel, or tells you to try again.

- **The timeline shows an overnight program correctly.** A program that starts in the evening and ends the next morning went past the end of the day. The timeline now shows the evening on the first day and the morning on the next day.

- **Arzopa wall panel: when you select a language in the first setup, the text and its direction change at the same moment.** Before, the page could show the old text in the new direction for a short time.

## [0.18.0-rc.6] - 2026-12-31

### Added

- **Filtration runs: the filter pump operates for the full time of its program.** The panel can stop the pump early, for example when the water has its set temperature. If you select "Sanitisation filtration run" for a filter pump program on the Schedules page, the app switches the pump on again. It does not do this if you switch the pump off, and not in Service mode. This is new and off by default.

- **The Schedules page tells you when a pool heater program overlaps the program of the filter pump.** The panel can then stop the pump before its off time. If the app scheduler is on, the note also tells you how to get the full filtration time.

- **Arzopa wall panel: the setup of the panel is in all nine languages, and "Select your language" is its first step.** Before, it was in English only. The dashboard and Quick Controls on the panel use the same language. You can change it later on the setup page, or in Settings on the panel. The change is for that panel only.

### Changed

- **The app changes the chlorinator output faster beside a real iAqualink.** On a panel with REV T or later, the app now adds its AqualinkTouch also if there is a real iAqualink on the bus. The real iAqualink keeps its status pages. The one-message commands and the change notices stay off beside a real iAqualink, because they can put it offline. To turn the AqualinkTouch off, set `jandy-fast-touch-panel` to `off`. In the Home Assistant add-on, set `jandy_faster_commands` to `off`.

### Fixed

- **After a change of the chlorinator output through the AqualinkTouch pages, the panel is no longer slow for some seconds.** The app opened the menu of the panel six times to go back to the home page, and the panel stops all displays for 1.5 seconds at each page. The app now goes to the home page directly.

- **The chlorinator output on the screen no longer changes between the old and the new value after a command.** The panel can report the old value for some seconds. The app now shows the new value during this time. If the panel still reports a different value 30 seconds after the command, the app reads it again and shows it.

## [0.18.0-rc.5] - 2026-12-30

### Added

- **The app can change the settings of a Jandy ChemLink.** Turn on `--jandy-chemlink-editing`, or **ChemLink changes** on the card **Panel features** of the Settings page. Then the Detailed view, the API and MQTT can change the pH and ORP targets, the alert limits, the feed times and the delays. The app accepts only values that the panel has in its menu, and reports a change as done only when the panel sends it to the ChemLink. This is new and off by default, because these settings control the chemical feeders.

- **The app can set the level of a dimmer and the colour of a light.** The web interface, the API and Home Assistant have the new controls. They are new and off by default. We made them with the training emulator of the manufacturer. To turn them on, use the card **Panel features** on the Settings page, or `--jandy-one-message-lights`. The panel must have revision T or later. To change a colour, the panel switches the light off and on again, together with all other equipment on that circuit.

- **The app shows the level of a dimmer.** Before, it showed only that the dimmer was on. The web interface, the API and Home Assistant show the level in percent.

- **The app shows the pattern of a laminar pulse controller.** With an auxiliary that has the label `Laminar Plsr`, the panel sends the selected pattern to the controller. The web interface, the API and Home Assistant show it as `Laminar Pulse`. The app can also select the pattern, with `--jandy-laminar-pattern` or the card **Panel features** on the Settings page. This is new and off by default. We made it with the training emulator of the manufacturer.

- **You can change the order of the equipment in Quick Controls.** Use the arrows in **Settings → Quick Controls**. All devices then show the same order.

- **A new alert, `iaqualink_stuck`, tells you when the panel still shows service mode to the iAqualink after service mode ended, and how to correct it.** This can occur after a quick change to Service and back to Auto.

### Changed

- **Fewer queries on a network link when the iAqualink is quiet.** A real iAqualink can stop its status reports, for example after service mode. The app then asked the panel for the same values two or three times each second. It now sends one query each 10 seconds, so there are fewer messages that can reach the panel too late. This applies if the panel polls a OneTouch.

- **The Schedules page shows when the app reads the controller programs.** A message stays on the page until the panel has finished, also if a different browser started the read. You cannot start a second read during that time. The active program group is now at the top of the page, also when the group has no programs.

- **The app keeps the last known settings of a ChemLink.** The panel sends them only when the ChemLink connects, or when you change one. With an equipment cache, the app now shows them after a restart too, with the mark "last known" until the panel sends them again.

- **Quick Controls says "Heater cooling down" while a heater cools down.** Before, it said "The heater cools down".

### Fixed

- **A schedule now identifies its device by the id, not by the name.** Before, if two auxiliaries had the same name, a schedule or an MQTT command with that name switched the first one. The list of devices in a schedule now shows each auxiliary, for example "Swim Jet (Aux3)", and a schedule stays correct if you change the name on the panel. Existing schedules get the id automatically if the name is unique. If it is not, the schedule does not run: edit it and select the device. Where the app can use only the menus of the panel, which show no id, it refuses a name that is not unique.

- **A change of a Spa Switch button is now checked on the panel, and cannot choose the wrong one of two auxiliaries with the same name.** Before, the app took the first auxiliary with that name, and reported success before the panel showed the change. If two auxiliaries have the same name, the app now refuses the change and tells you to give them different names on the panel. The search for a function also no longer stops too early on these panels, "OneTouch 4" can be selected, and a busy controller is reported as busy.

- **If the app starts while the panel is in service mode or timeout mode, it reads the OneTouch menus and the controller programs when the mode ends.** Before, it stopped this reading and did not start it again. On a network link, the app also sends only the question about the operating mode in these modes, and not its other routine Serial Adapter queries.

- **Certificates with a chain.** The app now sends all the certificates of the `--cert` file, so a file such as `fullchain.pem` works without `--cachain-cert`. Before, the app sent only the first one, and many clients refused the connection. `--cachain-cert` now also works with a file that has only the CA certificates. Before, such a file replaced the certificate of the server, and HTTPS did not work.

- **MQTT client certificates with a chain.** The app now sends all the certificates of the `--mqtt-client-cert` file to the broker. Before, it sent only the first one, and a broker that knows only the root certificate refused the connection.

- **No false warning about missing auxiliaries after a start.** If all auxiliaries had their own names, the app could log "Discovered 0 aux relay(s) ... but the model expects 7" although it showed all of them. It now also counts the auxiliaries that it restored from its cache, and waits up to 2 minutes for the panel to report the others.

- **The app shows the auxiliaries of the remote power centers C and D.** The model of a large panel, such as an RS-16, counts only two power centers, so the app ignored Aux C1 to C8 and Aux D1 to D8. Now it adds them when the board of that power center answers the panel.

- **The chlorinator setting is read soon after the computer starts.** If the app could not finish its first look through the panel menus, and the computer had started less than 5 minutes before, the app waited too long before it tried again.

## [0.18.0-rc.4] - 2026-12-30

### Added

- **The direct port of the Home Assistant add-on can use `https`.** It uses a certificate from the `/ssl` folder of Home Assistant. Set **Use https for direct access** to on. This is off by default.

- **The Arzopa wall panel can use `https` with a certificate from your own authority.** The setup page shows the name and the SHA-256 fingerprint of the authority. Compare it with a computer, and accept it. The panel does not skip any check.

- **The app shows the settings of a Jandy ChemLink.** The Detailed view, the API and MQTT have the targets and the alert limits for ORP and pH, the types of feeder, and the next cleaning and calibration. The app sees them when the ChemLink connects to the panel, and when you change a setting at the panel.

### Fixed

- **The app no longer puts a real iAqualink offline.** The fast touch panel, the one-message commands and the change notices take the status pages that a real iAqualink asks the panel for. With `auto`, these features now stay off if there is a real iAqualink on the bus, and they stop if one appears later. You can still turn them on yourself, after a warning. If your iAqualink phone app still shows the pool as offline after this update, turn the power of the iAqualink off and on.

- **In Fahrenheit, the + and - buttons change a target temperature by 1 °F.** Before, one press changed it by 1 °C, which is almost 2 °F, and the screen showed the old value until the panel answered. If the panel itself uses Celsius, one press stays 1 °C.

- **On a panel with a filter pump for the pool and one for the spa, Quick Controls starts and stops only the spa pump.** The pool continues to run.

- **A pool and a spa with separate equipment (Jandy "Dual" models) now show and operate at the same time.** Each one has its own filter pump, so the app shows both pumps, both water temperatures and both active bodies, and the dashboard switches each pump by itself. Before, only one body could be active, and the app hid the temperature of the other one. After heating, the panel keeps a pump on for some minutes, and the app shows that pump as running with the reason. Home Assistant has no "Circulation Mode" select on these panels, because the pool and the spa do not exclude each other. The dashboard also shows "Heater On" when any heater is on, and not only for the first one.

- **Diagnostics shows the screen of the emulated AqualinkTouch.** Beside a real iAqualink, the panel sends the emulated AqualinkTouch its pages but no status messages. Its card in **Diagnostics** was then empty and showed that it was still starting. The card now shows the page that is on the panel, with its texts and buttons.

- **The app reads more of the messages of heaters, chillers, dimmers and the Spa Link correctly.** `Offline` is now a fault for the LXi heater and the heat pump, as for the LX. With one heater for the pool and the spa, only the one that it heats shows as running. A chiller is one entry with the name `Chiller`. The keys of a Spa Link have the same numbers as in the list of the panel. An auxiliary with a dimmer shows as on when the panel shows its level, such as 75%, and the app can switch it off.

## [0.18.0-rc.3] - 2026-12-29

This version was not published. All its changes are in 0.18.0-rc.4.

### Added

- **You can select MQTT or Matter for your home app.** In the Home Assistant add-on, the new option *Connection to Home Assistant* selects `mqtt` (the default, no change for current users) or `matter`, which needs no broker. In the container, the setup screen has a switch for Matter next to the one for MQTT. If you select the two, the app tells you not to pair Matter with a Home Assistant that uses MQTT, because it shows each device two times. The Matter bridge add-on now operates with the stable and the Edge add-on. The Matter guide lists what Home Assistant shows with each method.

- **Direct access and wall panels.** In the Home Assistant add-on, the new option *Direct access on the local network* opens the web UI at port 8099, for a wall panel or a reverse proxy such as Nginx Proxy Manager. It is off by default. A login on that port stays optional. If the login is on, a wall panel does not need a password: select **Connect a wall panel** on the panel, and approve its code in **Administration → Kiosk**. The panel then connects by itself after each restart, until you revoke its key. It gets the access of the group that you select, and follows each change to that group. The new built-in group **Wall panels** can show and control the pool, and is the default.

- **The photo frame panel says why it cannot connect to the pool app.** It shows if the name was not found, if nothing answers on the port, if there is no answer, or if it does not trust the certificate. Before, a long address hid the message. You can also select http or https when you enter the address.

- **The photo frame panel keeps its approval on the SD card.** When you approve the panel in Aqualink Automate, it does not ask again after a restart, a power failure or an upgrade. If you enter the address of a different server, the panel deletes the key.

- **You can open the setup of the photo frame panel from Settings.** Before, you had to know that you must hold the top left corner of the screen. If the panel shows example data, a bar on each page says so and has a button to connect the panel to the pool app.

### Changed

- **The setup and the guides no longer tell you to use "listen only" on a network serial link.** A network serial link can deliver a reply late, and the app holds back the replies that it detects as late. The `listen_only` option stays available.

- **Quick Controls shows clearly which water is in use.** With one filter pump, only the pool or the spa has a temperature. The other one had `--`, which looked like a fault. Now it has a different style. The spa has a large start button, and the temperatures of the pool and the spa have the same size. With two filter pumps, both temperatures stay on the screen.

- **The simple screen has a new name, Quick Controls.** Its buttons and your settings stay the same. Its address is now `#quick-controls`, and the old address `#simple` still works.

### Fixed

- **Administration explains that the login is off.** Before, it showed the message "Cannot load entitlements (404)", and lists that were always empty.

- **Docker Compose keeps the setup when you replace the container.** The `docker-compose.yml` file now has a volume for the settings that you save in the web UI. Before, they were lost with the old container.

- **The photo frame panel opens the dashboard when the pool app starts again.** A slow start of the page could keep the panel on its setup page.

- **A person without administrator access can use Quick Controls before its first setup.** Before, the screen asked for the equipment selection, but only an administrator could save it, so the question did not go away. The screen now shows the equipment that it finds until an administrator makes the selection.

- **The sign-in window scrolls on a low screen.** Before, a phone that you hold sideways did not show the top and the bottom of the window.

## [0.18.0-rc.2] - 2026-12-28

### Added

- **You can select the features of your panel on the Settings page.** The new card shows the revision of the panel, the features that it supports, and the features that are on. If the revision of your panel is too old for a feature, you can still turn it on after you accept that it can fail. The selection applies after a restart of the app.

- **The photo frame panel shows the logo, the name and the version while it starts.** Before, it showed text from Linux and an empty screen. On a card from 0.18.0-rc.1, an upgrade adds the picture only to the second part of the start. Write the card again to see it from the beginning.

### Changed

- **The app now turns on the features that the revision of your panel has.** This is for the fast touch panel, one-message set points, one-message on/off commands, change notices, the correction of the panel clock, and changes of the Spa Link buttons. They were off by default before. A feature stays off if the panel is too old for it, or while the app does not know the revision. Each option (for example `--jandy-fast-touch-panel`) now has the values `auto`, `on` and `off`. In the Home Assistant add-on, `jandy_faster_commands`, `jandy_panel_clock` and `jandy_spa_link_buttons` replace `jandy_fast_commands`, `jandy_correct_panel_clock` and `jandy_spa_link_editing`.

- **After a quick restart, the app knows the panel model approximately 45 seconds sooner.** It now reads the Diagnostics page before the Equipment ON/OFF page, because the panel keeps the Equipment ON/OFF page open for approximately 45 seconds. The faster commands are thus also ready sooner.

- **The app now asks the panel if service mode or timeout mode is still on.** It asks one time each second while the panel is in one of these modes. Before, on a network serial link, it used only the text on the OneTouch screen. If the app only listens, it still uses the screen.

### Fixed

- **Service mode stays on until the panel ends it.** In service mode, the panel shows its Equipment Status screen for about 5 seconds of each 35. The app read this as the end of service mode. Thus it showed the message about service mode again and again, changed the Home Assistant sensors each time, and accepted commands during these seconds.

- **The app tells you when a network serial adapter (RFC2217) has the wrong settings.** The log now has a warning if the adapter does not use RFC2217, or if it uses a different baud rate or other line settings. Before, the log always said that the adapter accepted them. The app also sends the settings only after the adapter agrees, so an adapter that is set to raw TCP no longer puts them on the pool wiring. If the adapter asks the app to stop sending, the app obeys.

- **The log no longer shows a warning for each command when the app does not emulate the Serial Adapter.** The app then sends the command through a different device, so the message is now in the debug log only.

## [0.18.0-rc.1] - 2026-12-27

### Added

- **The app knows that the panel starts the filter pump to measure the water temperature.** With a heater or solar heat enabled, the panel runs the pump for about 3 minutes each hour, and then decides if it heats. The dashboard and a new Home Assistant sensor, Panel Activity, now show this. They also show when the panel keeps the pump on to cool a heater that stopped by itself. If only solar heat was on when you switch the pump off, the message says that, and not that a heater cools down. The app uses the times that we recorded on one RS-8 Combo REV T.

- **An SD card image makes an Arzopa P156W photo frame into a wall panel.** Write the card, put it into the frame, and answer the questions on the screen. The Android of the frame does not change. See the photo frame wall panel guide.

- **The simple screen can turn on more equipment with the spa.** In Settings > Simple screen, select the equipment in the column Turn on with the spa, for example the pool light. Start the spa then turns it on after the water flows through the spa. Nothing is selected at first.

### Fixed

- **A temperature set point is not lost if the serial link delays a message.** When the panel asked the app for the new temperature and that message arrived late, the app sent no answer, but counted the set point as sent. The app now sends the set point again from the start.

- **Change notices from the panel work beside a real iAqualink.** With the test options `--jandy-fast-touch-panel` and `--jandy-change-notices`, a panel refused the answer of the app and stopped contact. It also sends the notices to the real iAqualink, where the app did not read them. The app now keeps contact, reads the notices at each iAqualink address, and acknowledges status messages as a real iAqualink does.

- **A new chlorinator level is confirmed when the filter pump is off.** The app now uses the page that the panel shows after it saves the value. Before, the command ended as `Unconfirmed` although the panel had the new level. If a chlorinator command fails, the app shows the old level again.

- **The fast touch panel does not set the chlorinator to 0% by mistake.** With `jandy_fast_commands = pages` on a network link, the app could treat the question of the panel for the new level as a late message and send no answer. The panel then used 0%. The app now always answers this question, also for temperature set points and programs. It also compares the level that the panel shows, sends it one more time if it is wrong, and reports a failure if it stays wrong.

- **A relay with a name such as "Booster Pump" no longer shows two times.** The app also made a pump from the name on the OneTouch Equipment page, and kept it in the equipment cache. It now removes that second entry when it reads the name of the relay.

- **The additional AqualinkTouch for faster commands is also there after a quick restart of the app.** The equipment cache gave the type of the panel, but not its revision, so the app did not read the revision from the Diagnostics page. The app also took the address of its own panel from before the restart for a real AqualinkTouch. Both faults kept the faster commands off until the app had a longer stop.

- **A command soon after the start does not fail because the fast touch panel is not ready.** The app now sends it through a different emulated device until the panel polls the fast touch panel.

- **System Health no longer shows "Failed" for an equipment check that the app did not do.** The app compares the equipment with the panel model only when it reads the menus of an emulated OneTouch panel. In listen-only mode, or without that panel, there is no result. The Validation line now shows "Not done".

- **At start-up, the app reads the labels of only the auxiliaries that your panel model has.** Before, with `jandy_device_type = onetouch`, it also searched the Label Aux menu of an RS-8 for Aux B1 to Aux D8. That made the first reading longer and wrote hundreds of warnings to the log. If the app does not know the panel model yet, it still searches for all of them.

- **On a OneTouch, the app can now read the controller programs if some equipment has no program.** Before, it did not recognize the page of an equipment item with no program. It stopped there, and the Schedules page showed no controller programs. It also could not confirm the creation of the first program of an item, or the deletion of the last one.

- **The app no longer reads old characters of the panel as part of a name on a OneTouch.** Before, an incorrect character could follow a name, and the app could not find the end of the list of Spa Link functions.

- **The log no longer shows "Device class (AqualinkMaster, 0x00) not supported" at startup.** This is the address of the panel, and each reply from a device goes to it. There was no fault.

- **A Pentair pump that stops shows as off immediately, and the app no longer reports that it is lost.** While the valves turn between the pool and the spa, the panel sends power commands and does not ask for the status. The app ignored the answers of the pump to these commands. It thus showed the last speed for up to 30 seconds, and then wrote "watchdog expired" in the log.

- **Messages that contain the byte 0xFF are no longer damaged on a network serial connection (RFC2217).** The app sent this byte incorrectly, so the serial adapter could remove it, and the panel then refused the message. This affected the change notices of the panel and some temperature set points in one message, which are test features.

- **A Solar Heat entry from an earlier version goes away if the panel has no solar heating.** Version 0.17.0-beta.2 added this entry on each panel, and the equipment cache kept it.

- **The start-up reading completes on a panel that shows names in the Label Aux menu.** The app searched that menu for the numbers of the auxiliaries, stopped with a failure, and did not read the controller programs. It now skips the menu if the list shows only names. If the panel does not send its first screen, for example after a quick restart of the app, the app now reads the panel model from the Diagnostics page.

- **The Temperature Stale alert does not start for some seconds each time the filter pump starts.** With a heater or solar heat enabled, this occurred about once an hour. The alert now starts only if the pump runs for two minutes without a new water temperature.

## [0.18.0-beta.5] - 2026-12-27

### Added

- **The app can change what the buttons of a Spa Link do.** This is a test feature, and it is off by default. With `--jandy-spa-link-editing` (`jandy_spa_link_editing` in the add-on), the Settings page shows the eight buttons and the functions that the panel offers. If a page of the panel is not as the app expects, the app stops and changes nothing.

### Changed

- **Pages open faster on a slow display, such as a wall panel.** The menu now shows your choice immediately, also when the page itself needs more time. A slow device also prepares the other pages, except Diagnostics, while nobody touches it, so they open without a long wait. A return to a page keeps the present controls on the screen while new data arrives.

### Fixed

- **The Diagnostics page no longer sends requests to the server without a pause.** Before, an open Diagnostics page asked for all its data again after each answer, about 100 times a second, which kept the server and the browser busy.

- **On a network serial link, the app does not answer a panel message that reached it too late.** A late answer can count as a button press on a different panel. The app now finds many of these messages from the silence before or in them, and waits for the next poll. A command that waits goes out at that poll.

- **A house icon in the top bar opens the simple screen.** On a phone, it is in the **More** menu. Before, you could open the screen only from Settings or with its address.

- **The app no longer loses Pentair messages that the serial link splits, and they no longer delay Jandy messages.** When a group of bytes ended inside the first four bytes of a Pentair message, the app discarded that message. On a bus with both makes, a Jandy message also waited until an incomplete Pentair message was complete, so a reply could be late.

## [0.18.0-beta.4] - 2026-12-26

### Added

- **The app shows when a heat pump cools the water.** This is for a heat pump that connects to the panel with a data cable. The dashboard shows *Cooling*, the API has `heater_cooling`, and Home Assistant gets the binary sensor *Heat Pump Cooling*. The meaning of the value comes from the AqualinkD project.

- **The app knows that the panel lets a heater cool down.** After heating, the panel keeps the pump on for some minutes when you turn it or the spa off. The app now waits for that and does not show the command as not confirmed. If you press again, the app sends a second command only when that cannot switch the pump on again. The dashboard, the simple screen, and a new Home Assistant sensor show the cooldown.

- **The app reads more from the iAqualink pages of the panel.** It shows if the freeze protection is active (also in Home Assistant) and which OneTouch buttons are on, and it writes the pop-up messages of the panel to its log. We did not see the freeze protection operate on a real panel.

- **State of auxiliaries on remote power centers.** On panels with more than eight relays, the app reads the state of Aux B1 to D8 from the messages of the panel to each power center. The message layout comes from the AqualinkD project.

### Fixed

- **Menu rows are no longer shown as the model of the panel.** Before, when someone scrolled the System Setup menu on a OneTouch, the app could show menu rows as the model, type and revision. A false revision could also block or allow functions that need a minimum revision.

- **Status of Jandy Infinite WaterColors lights.** The app now reads the messages that these lights send, and shows their state and brightness. In Home Assistant, the sensor *Brightness* replaces the sensor *Colour Mode*, which never had a value. The message layout comes from the AqualinkD project.

- **The app now stops its routine Serial Adapter queries on a network serial link.** The limit had no effect, because the app did not count the messages that the controller sent to a OneTouch. If one of these queries is late, the controller can take it as a button press on a different panel.

- **Temperature units come from the panel when the app uses only the iAqualink pages.** Before, the app sent setpoints in Fahrenheit to a panel set to Celsius if it had no Serial Adapter connection.

- **The app sends no temperature setpoint before it knows if the panel uses Celsius or Fahrenheit.** Before, the app used Fahrenheit until the panel gave its unit, so a panel set to Celsius could get 82 in place of 28. The app now refuses the setpoint and gives the reason. The app also reads the unit from the OneTouch screens, so a setup with only a OneTouch works in the two units.

- **The app no longer loses messages from a network serial link.** When a group of bytes from the link ended after the first byte of a message, the app discarded that message. For example, it did not show Service Mode or Timeout Mode, and it did not answer some of the messages from the controller.

## [0.18.0-beta.3] - 2026-12-26

### Added

- **You can try the app in your browser, without a pool and without an installation.** The [demo](https://iainchesworthlabs.com/aqualink-automate/demo/) is the app of the latest release with a simulated pool, and it operates fully in the page. For a test on your own computer, the new option `--simulated-pool` (with `--dev-mode`) starts the app with the same simulated pool.

- **Test feature: on/off commands in one message, and change notices from the panel.** With `--jandy-one-message-switching`, the app can switch equipment on a Jandy panel also when it has no Serial Adapter. With `--jandy-change-notices`, the panel reports each change of the equipment to the app. In the Home Assistant add-on, set `jandy_fast_commands` to `pages_and_notices` or `all`. Both are off by default.

- **Test feature: faster chlorinator and set point commands beside a real iAqualink.** With `--jandy-fast-touch-panel`, the app emulates one more AqualinkTouch panel, which sends the complete chlorinator value and not steps of 5%. With `--jandy-one-message-setpoints`, it also sends temperature set points in one message. In the Home Assistant add-on, use `jandy_fast_commands`. Both are off by default. Do not use them on a slow network link.

- **The web interface shows when its values are old.** If the connection to the server stops, a banner shows the time of the values. The page now also finds a server that lost power or its network, usually in less than 20 seconds. The data loads again when the connection returns.

- **The app warns you when the clock of the panel is wrong.** The new alert `panel_clock_wrong` starts when the panel and the local time differ by five minutes or more for ten minutes, for example after a daylight saving change. Programs in the panel then start at the wrong time. The dashboard details, the API, and the Home Assistant sensor *Panel Clock Difference* show the difference in minutes. The app does not change the clock of the panel, unless you turn on `--jandy-correct-panel-clock`.

- **The app can correct the clock of the panel.** This is a test feature, and it is off by default. With `--jandy-correct-panel-clock` (`jandy_correct_panel_clock` in the add-on), the app sets the date and time of the panel to the local time when they are wrong, for example after a daylight saving change. It waits until no program of the panel starts or stops near that time.

- **A simple screen for people who only want to use the pool or the spa.** It shows the temperature and tells you if there is a problem with the water. One button starts and heats the spa, and one button turns everything off again. Lights, jets, and water features have large buttons. The first time, it shows what it found and asks you to confirm it. Open it from **Settings**, and make it the start screen of a device if you want.

- **The app now raises an alert when the controller goes into Timeout mode, as it does for Service mode.** The alert `timeout_mode` shows in the web interface and in the history, and goes to the webhook and to MQTT. Home Assistant gets the new sensor "Timeout Mode". The "Equipment problem" blueprint and the dashboards of the companion package include it.

- **An Android app shows the web interface on a wall panel.** It uses the full screen and can start with the device. It finds the server in your network, tests the connection, and tells you the cause if it cannot connect. It is a trial that you build from the source code. See `docs/wall-panel.md`.

### Changed

- **Energy use works without the history database.** The app and Home Assistant show the estimated power and energy after you enter the rated watts of a device. Without `--history-db` (the add-on option `enable_history`), the totals start again from zero when the app restarts, and Home Assistant continues to add them up in its own statistics.

- **The app shows changes of the equipment and does commands faster on Jandy panels.** It now reads the equipment lights that the panel sends in each Serial Adapter poll, so it sees a change at once and sends fewer queries. At start, it reads the equipment, temperature, and chlorinator pages first. A command no longer waits until the app has read all pages.

- **The web interface opens faster on slow devices.** The page now creates each view when you first open it, and not all the views at the start.

- **The address of the Home Assistant add-on repository now ends with `#main`.** It selects the released versions. If you already added the repository, do not change the address, because Home Assistant continues to use the released versions.

- **The dashboard uses the space better on tablets and wall displays.** The temperatures are larger. In landscape, all the cards of a pool and spa system fit on one screen.

### Fixed

- **Text on teal buttons is easier to read.** The dark theme now uses dark text, and the light theme uses white text. The dashboard also no longer shows "No reading yet" below a temperature that has a value.

- **A Jandy ChemLink shows ORP and pH.** The app read the ORP incorrectly and did not read the pH. We tested this with the Jandy simulator, and not with a real ChemLink.

- **The chlorinator controls stay inside their card.** Before, the labels and the Set buttons went past the edges. The sliders now have the full width of the card.

- **The container and the Home Assistant add-on use your time zone.** Before, the image had no time zone data, so the app operated in UTC, also when `TZ` had a different value. The schedules of the app, and conditions that use the local time, now use your time zone. If you changed their times to agree with UTC, change them back.

- **The checksum file now finds the downloaded `.deb` files.** `SHA512SUMS` and the `.sha512` files had a `~` in the names of the prerelease `.deb` packages, and the download page has a `.`. Thus `sha512sum -c` did not find the files.

- **A Jandy ePump shows the speed and power that the pump reports.** The app read the requests of the panel as if they came from the pump, and showed no pump. Now it shows each pump that replies, also in Home Assistant, and tells you when it stops replying. The layout of the replies comes from the AqualinkD project.

- **The web interface shows its own fonts when it is behind a path prefix.** Before, for example in the Home Assistant sidebar, the browser could not find the font files and used a system font.

- **The web interface shows its colours in older browsers.** Before, browsers before Chrome 111 showed no backgrounds, borders, or button colours.

- **Commands through the OneTouch menus are no longer slow or refused at random.** The app did not recognize the "Equipment Status" page, which the panel shows by itself about half of the time. It also refused commands while it read the chlorinator setting, every five minutes.

- **The date and time of the panel on MQTT are correct.** The topic `pool/configuration` always had `2000-01-01` and `00:00:00`. It now has the values that the panel sends, or null if the app does not know them.

- **The panel type, revision and part number show without a OneTouch.** The app reads them from the Help page of the iAqualink, and gets the type from the Serial Adapter. Before, it showed only a number such as `0x1978`.

- **A page that is open while the app starts now shows when the app is ready.** Before, the web interface could stay on "Starting", with its controls disabled, until you loaded the page again.

- **An open page shows immediately that the controller goes into or out of Service mode, and now also Timeout mode.** Before, the web interface showed Service mode only after you loaded the page again, and it did not show Timeout mode, although the controller accepts no commands in it. MQTT and Home Assistant also get the change of `equipment_mode` immediately.

- **The minus button decreases the temperature setpoint again.** It sent the same value, because half a degree was rounded up.

## [0.18.0-beta.2] - 2026-12-25

### Added

- **A new Home Assistant add-on adds your pool equipment to Apple Home and other Matter apps.** Install **Aqualink Matter Bridge (Edge)** from the same repository as **Aqualink Automate (Edge)**, and pair with the code in its log. The main add-on does not change. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md#matter).

### Changed

- **The add-on option `install_companion_package` also installs the helpers package and the dashboards.** The add-on copies them to `aqualink-automate/` in the configuration directory of Home Assistant. They have no effect until you add them to `configuration.yaml`.

- **The app stops its emulated iAqualink when there is a real one on the bus.** The app looks for replies from a real iAqualink at any of its addresses. When it finds one, only the emulated iAqualink stops: the emulated OneTouch and Serial Adapter continue to read the panel and send commands. If there is no real iAqualink, nothing changes. To keep the emulated one, set `--jandy-disable-presence-gating`.

- **On a network serial link, the app sends fewer messages to the panel.** While an iAqualink reports the pool status, the app no longer sends its routine Serial Adapter queries, because the panel can take a late one as a button. Commands do not change, but the app can need approximately 20 seconds to show a change that you make at the panel. To send the queries again, use `--jandy-allow-network-queries`, or `jandy_allow_network_queries` in the Home Assistant add-on.

### Fixed

- **The Home Assistant package does not hide failures.** The dashboards tell you if the app is offline, if the controller sends no data, or if the entity ids have a suffix such as `_2`. Before, the dashboard could show "No active alerts" with no data. An activity scene does not start if its equipment is missing, and it does not show "off" while its equipment is on. The chlorinator and pump automations tell you if the equipment did not come on. The showcase dashboard shows all the alerts. The temperature change and the spa readiness are correct for °F.

- **No energy cost is given when you have not set a tariff.** The API and MQTT gave a cost of 0, and a currency without a rate showed a cost of 0 in the app and in Home Assistant. Energy and power are still reported. If you set a tariff later, the days before it show energy without a cost.

- **The app no longer shows the solar heat setting as an "Extra Aux" switch.** The controller reports the two in the same way, and has only one of them. When the app sees that solar heat is enabled, it removes the Extra Aux entry. The Solar Heat entry still shows the setting. If you gave Extra Aux a name, or set it to always show, it stays.

- **The app sends no commands while the panel is in service mode.** In service mode and timeout mode, the app now refuses all commands for the equipment. Before, only the schedules of the app stopped, and a command from the web UI, MQTT or Matter was still sent.

- **The app no longer opens the wrong OneTouch menu page when a menu item is missing.** While the chlorinator has no power, the controller does not show Set AquaPure in its menu. The app selected the line where that item normally is, and opened the editor for the controller's date and time every few minutes. It now presses no key if the item is not on the screen, and does not open the date and time page at start-up. It reads the chlorinator Pool/Spa % again when the chlorinator is online, and then closes the page. Before, if the chlorinator was off when the app started, it did not read them again until you restarted the app.

- **The app checks the OneTouch screen again immediately before it presses Select.** The controller can change the page between two messages, for example when it restarts. The app could then press Select on a different page or row, and this can switch equipment. It now does not send a key if the screen has changed. When it changes a temperature, a chlorinator % or a spa switch button, it saves only the value that the screen shows at that moment.

- **The app stops sending commands when its replies reach the panel too late.** On a slow serial link, the panel can take a late reply as a button on a keypad or a spa remote, and switch equipment that nobody selected. When the app sees a sign of this, on any address that it emulates, it now cancels the commands that wait, and sends no commands for at least one minute. If the signs continue, it sends nothing at all, for a maximum of five minutes each time. The new `replies_paused` alert ("Replies Paused" in Home Assistant) shows this. This does not make a slow network link fully safe, so the app also writes a warning when it controls the pool through a network serial link. The Home Assistant add-on has a new `listen_only` option, with which the app sends nothing to the panel.

- **A late reply can no longer move the cursor in the OneTouch menu while the app uses it.** The controller can take a late Serial Adapter query as the key "line down". The app could then select the row below the correct one. Now the app sends no Serial Adapter queries while it uses the menu, and it waits two seconds before it presses the first key. Commands are still sent, but values from the Serial Adapter do not update during that time.

- **Circuits that have the same label on the panel are now separate in MQTT and Home Assistant.** Before, they shared one switch, which showed the state of any of them and operated only one. The circuit with the lowest number keeps its topics and its entity. The others get the circuit name, for example `swim_jet_aux3` and **Swim Jet (Aux3)**.

## [0.18.0-beta.1] - 2026-12-25

### Added

- **Move a controller program into the app.** Each controller row has **Move to app** (`POST /api/controller/schedules/{id}/adopt`). The program becomes an on schedule and an off schedule in the app. The app deletes the program from the controller only after it saves the schedules. You cannot move a program that turns on and off at the same time.

- **The app keeps a history of the alerts.** With a history database (`--history-db`), the app stores the start and end time of each alert. The Trends page lists the alerts, and the new `GET /api/alerts` returns the active and recorded ones. If an alert is still active after a restart, its entry continues. See [docs/usage-and-api.md](docs/usage-and-api.md#get-apialerts).

- **The app can send alerts to a phone.** The alert webhook can send notifications through [ntfy](https://ntfy.sh/), and can add an `Authorization` header. It repeats an active alert every 24 hours. To configure this, use the Settings page, or `--alert-webhook-format`, `--alert-webhook-authorization`, and `--alert-webhook-repeat-hours`. **Save and send test** in Settings shows if the server accepted a test notification. See [docs/configuration.md](docs/configuration.md#alerts-on-a-phone).

- **You can make and restore a backup from the command line.** `--backup-to` saves the schedules, preferences, equipment cache, groups, and configuration in one file. If you set a passphrase, the file is encrypted and also contains the users, API keys, and other secrets. `--restore-from` examines the full backup before it changes data, and keeps a copy of the files that it replaces. The restored schedules are disabled until you enable them. `--backup-history-to` and `--restore-history-from` do the same for the history database. See [docs/configuration.md](docs/configuration.md#backup-and-restore-options).

- **You can make and restore a backup in the web UI.** The Administration view has a Backup tab, and the API has `/api/backup` and `/api/backup/restore`. The app examines the backup immediately, and restores it at the next start. This requires `--auth-mode enabled`. See [docs/usage-and-api.md](docs/usage-and-api.md#backup-and-restore).

- **The web UI and the HTTP API show if the panel applied a command.** The response to an accepted command has a `command_id`. Use it with `GET /api/equipment/commands/{command_id}` or the new `CommandOutcome` WebSocket event. The dashboard shows a new setpoint or chlorinator value as applied only after the panel confirms it. If the panel does not, the dashboard shows "Not confirmed". Clients that ignore the new field operate as before. The command status now appears adjacent to the setpoint and chlorinator controls, and not at the bottom of the page.

- **MQTT reports the result of each command.** The heater, chlorinator, circulation, and device commands now publish a response, as `setpoint` and `device` did before. A response has a `command_id`. The new topic `response/outcome` shows if the panel applied the command. If the controller is busy, the status is now `busy`, and not `error`.

- **The app now monitors each accepted command until it has a result.** "Accepted" means only that a controller received the command. The recent commands of a controller (`/api/diagnostics/emulated-devices`) now also show the result with the reason. The panel reported the new state (`Applied`), the panel did not report it (`Unconfirmed`), or the app did not send the command (`Failed`). The app does not send a command again automatically.

- **There is an alert for one device that does not respond.** The new `device_lost_comms` alert ("Device not responding") shows the name of a device that responded before, but sent no data for more than five minutes. It applies to chlorinators, heaters, chemistry controllers, lights, and Pentair pumps and controllers on the RS-485 bus. The alert appears in the web UI, in the webhook, and as a problem sensor in Home Assistant. It does not apply to addresses that never responded, or when there is no data on the full bus. It also does not apply to equipment that gets its power with the filter pump, while that pump is off. See [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md#alert-binary-sensors).

- **You can create, edit, and delete controller programs on the Schedules page.** Each controller row has Edit and Delete. **New controller program** opens a form with only the days that the controller accepts (each day, weekdays, weekends, or one day). The app asks you to confirm before it deletes a program. The page shows if the controller confirmed a change. You cannot change the device of an existing program.

- **The app calculates the approximate electricity use and cost.** In **Settings → Energy**, type the power of each device in watts. For the cost, also type your peak and off-peak rates. The dashboard shows the current power and the energy of today. The Trends view shows each of the last 30 days, and `GET /api/energy` returns the same data. With MQTT and Home Assistant discovery, there are sensors for the power, energy, and cost. The totals require `--history-db`, and the history retention period does not apply to them. See [docs/usage-and-api.md](docs/usage-and-api.md#energy).

- **The web UI has a guided setup.** On a new installation, the web UI helps you to select the serial port or network adapter. It tests the connection without sending data to the controller. You can also set up control, MQTT, history, and schedules. The settings apply after a restart. See [docs/usage-and-api.md](docs/usage-and-api.md#quickstart-first-run).

- **Home Assistant can show the pool, the spa, and each chlorinator as separate devices.** To enable this, use `--ha-child-devices`, or `ha_child_devices` in the add-on. It is off by default, because it requires Home Assistant 2026.11 or later. Entity IDs and history do not change. See [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md#child-devices).

- **Home Assistant shows a thermostat for the pool and for the spa.** Each `climate` entity has the current temperature, the setpoint, and the state of the heater (off, idle, or heating). You can use it with the thermostat card, voice assistants, and climate automations. It appears if the pool or the spa has its own heater. The existing setpoint and heater entities stay. See [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md#dynamic-device-entities).

- **A Home Assistant add-on that you install again can keep its entities and their history.** Set the new `ha_device_id` option to the device ID of the earlier installation. Home Assistant then does not create a second set of entities with `_2` in their IDs. At each start, the log shows the current ID, and the name of each other Aqualink Automate device on the broker. `--ha-device-id` now accepts only letters, digits, `_`, and `-`, the same as Home Assistant. See [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md#device-id-and-reinstalls).

- **Heaters report if they operate, and their faults.** This applies to a Jandy LX, LXi, or heat pump heater on the RS-485 bus. The REST JSON has the new fields `heater_running` and `heater_faults`, and there is a new `HeaterUpdate` WebSocket event. The data is also in MQTT, Home Assistant, and the Detailed view. Before, the app ignored the messages from the heater. The names of the faults come from the simulators of the manufacturer. See [docs/usage-and-api.md](docs/usage-and-api.md) and [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md).

- **You can export the history, and see longer periods in Trends.** Trends shows 90 days and one year, and **Export CSV** downloads the selected series. The new `GET /api/history/export` returns the stored samples as CSV. See [docs/usage-and-api.md](docs/usage-and-api.md#get-apihistoryexport).

- **The app keeps a summary of the history for each hour, for five years.** Trends can thus show a year, and the app does not have to keep all the samples. The new `--history-summary-retention-days` sets how long the app keeps the summaries. See [docs/configuration.md](docs/configuration.md#history-options).

- **Home Assistant add-on: sign in with Home Assistant.** With `enable_auth` on, the new `home_assistant_sign_in` option uses the Home Assistant user when a person opens the web UI from the sidebar. `home_assistant_sign_in_group` sets the permissions. If it is empty, the person gets no permissions by default. The direct LAN port still requires a password. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md).

- **You can turn Jandy colour lights on and off.** `--jandy-light-aux-map` (for example `0xf0=Aux3`) sets the aux relay that supplies a colour light. The dashboard and the API then have a control for the light. Home Assistant has a `light` entity, and not the read-only binary sensor. Without this option, the lights are read-only. The colour mode is always read-only. See [docs/configuration.md](docs/configuration.md). (#188)

- **Matter has controls for spa mode, chlorinator boost, and the chlorinator output for the spa.** Home apps show a switch for the chlorinator boost. Systems with a pool and a spa also have a switch for spa mode, and a separate level for the spa output. See [docs/MATTER.md](docs/MATTER.md#device-mapping).

- **A new script measures the response time and the CPU use.** `scripts/measure-runtime.py` runs the app with a simulated bus. It reports how quickly the app responds to the panel, and the CPU use when there is no data.

- **The Administration view has a Sign-in tab.** It shows the configuration of the single sign-on, and the app group for each provider group. It also shows why the last OpenID Connect sign-in failed (`GET /api/signin-providers`).

- **You can sign in through OpenID Connect.** With `--auth-provider-oidc`, the sign-in card has a button for a provider such as Authelia, authentik, or Keycloak. The app uses the authorization code flow with PKCE. `--oidc-ca-file` adds a private certificate authority. This is off by default. See [docs/configuration.md](docs/configuration.md#authentication-and-identity-options) and [docs/SECURITY.md](docs/SECURITY.md#sign-in-through-openid-connect).

- **The Schedules page shows if the controller changes program groups by date.** The app gets this data when an AqualinkTouch shows its Program Group page. Until then, the page does not show it. `GET /api/controller/schedules` has the new field `auto_switch` (`true`, `false`, or `null` if not known).

- **You can sign in through a reverse proxy.** With `--auth-provider-proxy`, the web UI signs users in from the headers of a trusted proxy such as Authelia or authentik. You must list the address of the proxy (`--auth-proxy-trusted-cidr`). A provider group gives only the permissions that you set in `--auth-proxy-group-map`. For the listed addresses, the app now uses `X-Forwarded-For` for the rate limits and the audit log. This is off by default. See [docs/configuration.md](docs/configuration.md#authentication-and-identity-options) and [docs/SECURITY.md](docs/SECURITY.md#sign-in-through-a-reverse-proxy).

- **The app publishes the speed, power, and flow of variable-speed pumps.** The values are in the REST JSON for devices and buttons, a new `PumpUpdate` WebSocket event, and MQTT. They are also in three Home Assistant sensors for each pump, the Trends view, and the Detailed view. If the pump does not report, the values are null, and not 0 rpm. The app reads only Pentair variable-speed pumps. See [docs/usage-and-api.md](docs/usage-and-api.md) and [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md).

- **The app reads the controller programs automatically.** You do not have to open the schedule page on the panel. With an emulated AqualinkTouch or OneTouch, the app reads the programs one time at startup. To read them again, use **Read programs** on the Schedules page (`POST /api/controller/schedules/refresh`). A OneTouch gives only the first program of each equipment item. If there are more, the Schedules page tells you, and `unread_programs` has the number. If no panel can read the programs, the page now tells you, and does not show "not captured yet". `GET /api/controller/schedules` has the new field `revision`, which increases with each reading.

- **The settings that the app saves are in a separate file.** The command line has priority over `--settings-file`, and `--settings-file` has priority over the configuration file. The app never changes the configuration file. See [docs/configuration.md](docs/configuration.md#saved-settings).

- **Schedules can use the air, pool, and spa temperature, and the salt level.** You can add conditions to each schedule, which must be true at its start time. There is also a new type of schedule that starts when a reading becomes higher or lower than a value. If a reading is missing or too old, the schedule does not start. See [docs/usage-and-api.md](docs/usage-and-api.md#schedules).

- **The Schedules list shows the last run of each app schedule.** Each entry shows the time, and if a controller accepted the command, rejected it, or was busy. `GET /api/schedules` returns the same data as `last_result`. See [docs/usage-and-api.md](docs/usage-and-api.md#schedules).

- **Schedules can start one time on a date, or at sunrise or sunset.** A one-time schedule starts at its date and time, and is then disabled. A sunrise or sunset schedule can start a maximum of 6 hours before or after that time. For sunrise and sunset, set the location of the pool in Settings. The app calculates the times, and does not send the location to other systems. See [docs/usage-and-api.md](docs/usage-and-api.md#schedules).

- **The last run of a schedule shows if the panel applied the command.** When the result is known, the status changes from `accepted` to `applied`, `unconfirmed`, or `failed`. For a scene, it is the result of its worst action.

- **A schedule can do more than one action in sequence.** For example, it can change to spa mode, set the temperature, and turn on the heater. New actions turn the pool, spa, or solar heater on or off, start or stop the chlorinator boost, and set the chlorinator output for the spa. If the controller rejects an action, the sequence stops. See [docs/usage-and-api.md](docs/usage-and-api.md#schedules).

- **The API has functions for the setup.** `/api/setup` shows and saves the serial connection, emulation, MQTT, history, and schedules for the next start. `/api/setup/serial-ports` lists the serial ports. `/api/setup/test` examines the connection for data from a controller, and sends no data. See [docs/usage-and-api.md](docs/usage-and-api.md#setup).

- **Debug builds stop if the incorrect thread uses shared state.** The state hubs, the device graph, the serial protocol task, WebSocket messages, and MQTT messages have no locks, and only one thread must use them. Release builds did not change.

### Changed

- **Promote now completes the move.** The two app schedules stay active until the controller lists the new program, and the app then removes them. Before, they stayed active together with the program. If the controller does not confirm the program in 10 minutes, the app keeps the schedules. If one device has more than one on/off pair, Promote now uses the correct pair, and not the first one. The app rejects a disabled schedule, a schedule that is already in this procedure, and a program that the controller already has. For a pair that continues after midnight, the off schedule must be on the subsequent day.

- **A WebSocket connection now closes in 5 seconds after you revoke its credential.** Before, the time changed with the load of the main loop. The device timeouts, chlorinator updates, and MQTT messages also use timers now, and do not depend on the main loop.

- **The app sends the Home Assistant discovery data only when it changes, and one time after each connection to the broker.** Before, the app sent it with each status message, every 5 seconds by default.

- **Home Assistant entities have more data.** The mode, output state, and health sensors list their possible values, and the automation editor shows them. The alerts, Equipment Mode, and chlorinator health are now diagnostic entities. On a new installation, the "Last Updated" sensors are disabled by default.

- **Pool entities in Home Assistant become unavailable when the pool controller does not send data.** Before, they kept their last values, so you could not see that there was no serial data. The new retained topic `status/panel` has this state. Uptime and the alert entities stay available. See [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md#availability-and-last-will).

- **The Home Assistant Uptime entity is now the time when the app started.** Before, it was a number of seconds that changed with each status message and filled the Home Assistant database. The entity ID is the same. If an automation uses the value as a number, you must change that automation. Home Assistant can ask you to delete the old long-term statistics. `system/status` keeps `uptime_seconds`, and also has `started_at` now.

- **The server responds with `413` if a request body is too large.** Before, the server closed the connection without a response.

- **Matter no longer shows colour-light controllers.** The app rejected all commands for them. Matter still shows the relay that turns the light on and off.

- **The chlorinator level in Matter home apps is now a percentage of the full output.** An output of 50 % shows as 50 %, and not as 20 %. Before you install this release, examine all Matter automations that set the chlorinator level, because the same level now gives a different output. The level is the output setpoint for the pool, and not the current output.

- **The app uses less processor time when it waits.** The polling loop is gone: the app sleeps until serial data, a timer, or network activity needs work, and handles serial data when it arrives.

- **Linux packages now keep the preferences, schedules, and equipment cache by default.** Before, the configuration in the package did not set these files. A restart thus deleted the settings from the web UI, and the scheduler was off. The files are now in `/var/lib/aqualink-automate`. An upgrade does not change a configuration file that you edited. See [docs/configuration.md](docs/configuration.md#scheduling-and-preferences-options).

- **The text in the web UI, the command-line help, and the guides uses plain language.** Sentences are shorter, and each item has one name. For example, "web UI" and "sign in" are now the same on all pages. Options, API fields, and entity names did not change. The rules are in [docs/writing-style.md](docs/writing-style.md).

- **The documentation has a new address: <https://iainchesworthlabs.com/aqualink-automate/>.** The site also has new product, support, and privacy pages. The pages at the old address redirect to the new ones. The APT and DNF package repositories do not move. Installed systems continue to get updates, and you do not have to do anything.

- **The APT and DNF package repositories keep the newest five versions.** To get an older version, download its package from the [releases page](https://github.com/iainchesworthlabs/aqualink-automate/releases).

- **The app sends WebSocket, MQTT, and serial messages immediately.** Before, a polling loop examined each connection for messages to send.

- **The app starts without a connection to the controller.** Before, it stopped if it could not open the serial port. Now the web server starts, and the app tries to open the port again. The app still stops if the web server is disabled.

- **The company menu and footer on the product pages list the product groups, not each product.** They also link to the contact page of iainchesworthlabs.com.

### Fixed

- **Save on the Settings page no longer resets the stored preferences when sign-in is off.** The page showed the default values and not the stored ones. **Save** thus replaced the stored values, and removed the alert webhook URL.

- **The history no longer shows usual readings when there is no serial data.** The sample that is recorded every five minutes repeated the last known values. The history now has a gap.

- **The serial-comms-loss alert no longer stays on when the bus has only Pentair equipment.** The app decoded the Pentair messages but did not count them, so the alert detected no traffic.

- **The log now shows when a webhook rejects an alert.** The app ignored all responses other than 2xx. It also decoded the percent-encoded characters in the webhook URL, and now sends them without a change.

- **The app now removes old history at startup, and not only each day.** An app that started again each day never removed the history that was older than the retention period.

- **A page now shows the alerts that occurred before you opened it.** The web UI received only the changes of alerts. A page that you opened during a fault showed no alert, and a page that connected again could show an old one. The first `SystemStateUpdate` message now contains the active alerts in `alerts`. See [docs/usage-and-api.md](docs/usage-and-api.md).

- **A kiosk that signed in with the PIN stays signed in.** The app could not refresh the session. The kiosk thus went back to the Guest scope when its first access token expired (after 15 minutes by default, `--jwt-access-ttl`). If you change or disable the PIN, the kiosk sessions still stop immediately. See [docs/SECURITY.md](docs/SECURITY.md).

- **A write that fails no longer replaces a good file.** When the disk was full, an incomplete temporary file could replace the schedules, preferences, equipment cache, or authentication file. The app now examines the result of the write first.

- **The app no longer loses commands that a controller cannot send.** If the panel does not poll an emulated Serial Adapter, the adapter now rejects setpoint, heater, and pool/spa mode commands. The app then tries a different controller. An emulated Serial Adapter also sends all the commands between two polls. Before, it sent only the last one, so a pool setpoint and a spa setpoint in one request did not both reach the panel. An emulated AqualinkTouch reports "busy" (HTTP `409`) while an earlier command is in progress. Before, the new command replaced the earlier one. It also stops if the panel does not ask for a value. A controller that had a timeout operates again when the panel polls it, without a restart of the app. The app discards the commands from before the timeout, and does not send them late.

- **The app no longer replaces a schedules or preferences file that it cannot read.** Before, the app continued without the data, and the next change replaced the file. It now first keeps a copy as `<file>.damaged`.

- **The app now detects a Jandy chlorinator that does not respond.** Before, the app counted the polls of the controller as data from the chlorinator. It thus continued to show the last state.

- **If you turn off a heater through the OneTouch, the heater no longer turns on.** The panel has only one button for on and off. The app always pressed it for "off", also when the heater was already off. A schedule could cause this. The app now reads the state on the panel first, and presses the button only if the state must change.

- **"Spa Heat" and "Spa Pump" no longer control the incorrect equipment through the RS serial adapter.** A command for the spa heater changed the system to spa mode, and a command for the spa pump changed the filter pump. A different controller must now send these commands. If the serial adapter is the only emulated controller, the app thus rejects `button_on` and `button_off` for a heater or a separate spa pump. For a heater, use `heater_on` and `heater_off`.

- **A change from spillover to pool mode now turns off the spillover.** Before, the app sent only the spa command, so the spillover stayed on.

- **If you turn off the chlorinator boost, a boost no longer starts.** An iAqualink panel has only one button for boost on and off. The app pressed it for "off", also when there was no boost. It now presses the button only if the state must change. If the state is not known, the OneTouch does the "off" command, because its boost page shows the state. Without an emulated OneTouch, the app rejects "off" while the state is not known.

- **In the OneTouch menus, the app no longer presses Select on an incorrect row.** If the cursor stopped before the correct row, the app pressed Select at that position, which could turn equipment on or off. The app now stops with an error.

- **Commands from Home Assistant and MQTT now go to the pool controller.** The app rejected all switch, setpoint, chlorinator, heater, and circulation commands with "Command dispatcher not available". The setpoint entities now also use the temperature unit from the preferences.

- **Home Assistant shows "unknown" for temperatures, setpoints, and chlorinator values that the controller does not report.** Before, the app sent an empty value. Home Assistant ignored it and kept the previous reading. Missing chlorinator values also caused a template warning in the Home Assistant log for each status message.

- **Trends shows the correct operation time of equipment for long periods.** Before, the app used the average of the on and off samples, so short operation times were not clear. Equipment that was on for the full period did not appear. The minimum and maximum of a reading are now also exact.

- **Temperatures and setpoints from an iAqualink interface are correct for panels without all the heaters, and for Fahrenheit panels.** The status message lists its fields, but the app used a fixed layout. If a panel did not send one field, all the temperatures were incorrect (a pool at 58°F showed 26,758.4°F). The app also read the values from a Fahrenheit panel as Celsius. A heater that the panel does not report no longer appears as a device. (#257)

- **A network error or a busy server no longer signs you out of the web UI.** Before, if the app could not refresh the session for one of these reasons, it deleted the session and the "Remember me on this device" selection. It now does this only if the server rejects the refresh token. If not, it keeps the session and tries again. "Remember me" now also operates after you start the browser again. Before, the sign-in card appeared although the session was still valid.

- **The app no longer replies to the controller when it is too late.** If the serial data arrived late and in groups, for example through a network adapter, the app replied to messages that the controller no longer waited for. The controller could use such a reply as the reply of a different address, and then send messages to equipment that is not installed.

- **Matter controls that had no effect now operate.** You can turn off a heater or the chlorinator. If "on" and "off" come quickly one after the other, the bridge sends the two commands. If the app rejects a command, the home app shows the real state again.

- **Matter devices agree with the equipment.** They use the display names from the web UI. They are not reachable while the app does not respond, and the bridge removes them when the equipment is no longer there.

- **Matter commands operate with `--api-require-csrf-header`.**

- **Matter temperature sensors and thermostats show real values.** The bridge read the temperature format of the API incorrectly. Temperature sensors thus never appeared, and thermostats had no reading and always started at 28 °C. Thermostats now show the water temperature, the setpoint, and the heat or off state of the pool or spa. The maximum setpoint is 40 °C, and not 30 °C.

- **The `--matter*` options now have an effect on the Matter bridge.** In the Docker image, `--matter false` (or `matter = false` in the configuration file) did not stop the bridge, and new controllers could pair with it. Only `MATTER_ENABLED=false` stopped it. The image also ignored the options for the storage path, status port, passcode, and discriminator. It now sends all these options to the bridge. An option has priority over the related `MATTER_*` variable.

- **MQTT no longer reports a pH, ORP, or salt level of 0 when there is no reading.** `pool/chemistry` now has null for a value without a measurement. Home Assistant thus shows the sensor as unknown, and does not record 0. See [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md).

- **An incorrect MQTT message no longer changes the chlorinator.** If a percentage was not a number, the app sent 0 % to the panel. If a boost message was not `ON`, the app turned off the boost. The app now rejects these messages.

- **On a OneTouch, the app refuses to change a controller program if the panel has more than one equipment item with that name.** Before, it used the first one in the list, which could be the incorrect one. The app also compares the full name, so a request for `Spa` does not open `Spa Heat`.

- **On a OneTouch, the app now presses the correct keys in menus.** Before, the app could choose a key while the panel was still drawing the page. The next step then replaced that key, so the change was not completed. This applied to controller programs and to the other settings that the app changes through the OneTouch menu.

- **The app no longer lists programs that you deleted at a OneTouch panel.** It removes them the next time it sees the program page of that equipment.

- **`PUT /api/controller/schedules/{id}` rejects a changed `target` with `400`.** A panel cannot move a program to different equipment. Before, the app changed the incorrect equipment, or did not complete the change.

- **On a OneTouch, the app no longer edits or deletes an incorrect controller program.** Before, the app opened the program page of the equipment and changed the program that was on the screen. If the equipment had more than one program, this could be the incorrect one. The app now compares the program on the screen with the requested one. If they are different, it stops and writes a warning to the log. When the app creates a program, it also makes sure that the correct equipment is open.

- **A pump or heater that is off now shows as off with the OneTouch emulation.** The Equipment Status page of the OneTouch lists only the equipment that is on. The app ignored the ON/OFF page for equipment that it already had. Without iAqualink emulation, the filter pump thus continued to show "Running". The app now gets the "off" state from the ON/OFF page.

- **The app now detects Pentair IntelliFlo pumps.** Before, it ignored one byte of the Pentair message header. It thus rejected messages from real pumps, and counted them as checksum errors. The app no longer shows Pentair controllers, because it would read their temperatures incorrectly. The app cannot read IntelliChlor chlorinators or control Pentair equipment yet.

- **With a OneTouch and an AqualinkTouch, one panel no longer replaces the list of controller programs from the other.** A OneTouch shows one program at a time, and its incomplete list replaced the full one.

- **The Schedules page shows the controller programs when the app scheduler is disabled.** Before, the page did not show them.

- **The app no longer loses the first equipment command after a change to a controller program on an AqualinkTouch.** Before, the app stayed on the schedule list, where the equipment buttons are not available. It now goes back to the home page.

- **Old failed sign-ins no longer lock an account.** Five wrong passwords locked an account even when they were months apart. Failures now count together only when each one is within 15 minutes of the one before. The kiosk PIN follows the same rule.

- **Every sign-in now removes expired sessions.** Only sign-ins through an identity provider did so before, and the saved session file kept growing.

- **The low salt alert clears when you turn the salt check off.** An alert that was already on stayed on until salt was checked again.

- **Auxiliary rediscovery works after automatic start-up.** It reported that rediscovery was not available when the OneTouch controller started after the web server.

- **The time labels on the Trends charts are in the correct positions.** On the 6-hour, 7-day, 30-day and 1-year ranges, some labels were at the wrong time.

- **A pump or heater that stops no longer shows as on with a OneTouch.** The Equipment Status pages list only equipment that is on, and the app did not notice when a line went away. It now shows the equipment as off after about one minute without its line.

- **A schedule still operates if the controller is busy at first.** Before, the scheduler sent each command one time, and only wrote a busy response to the log. It now tries again every 5 seconds, for a maximum of 5 minutes. It stops if you change the schedule, if a later schedule controls the same equipment, or if the panel is no longer in its usual mode.

- **Schedules do not start while the panel is in time-out mode.** Before, only service mode prevented them.

- **The app no longer deletes schedule entries that it cannot read.** Before, the next save removed them from the schedules file. The app now keeps them without a change.

- **The serial adapter asks for the correct status of the cleaner and the spa spillover.** On a panel with the cleaner option, the app sent a query that returns the salt level. The app now uses the device for the two queries, the same as for the auxiliary relays. It also reads the salt response correctly.

- **A serial write that fails no longer causes full CPU use.** Before, the app tried to send the message again and again. It now discards the message and counts a transmission failure. A full network send buffer no longer stops the app.

- **On Linux and macOS, the app no longer reports a disconnection when a USB serial port has no data.** Before, the log showed "Serial port connection closed by peer" for each read without data.

- **The app opens a lost serial connection again automatically.** Before, after a remote serial connection stopped or a USB adapter was disconnected, you had to restart the app. The app also wrote a warning to the log again and again. It now writes one message and connects again, with 1 to 30 seconds between attempts. If a remote adapter loses its power, the app detects this in approximately one minute. The app discards the replies that it did not send, so they cannot go to the bus late.

- **The app connects again if a remote serial connection sends no data.** A serial bridge can stay connected while its own connection to the adapter is down. If there is no data for 60 seconds, the app now connects again, and repeats this until there is data. The detailed health report has a new `serial` check, which shows a lost connection and a connection without data. In RFC 2217 mode, the app now sends the correct value for "no flow control". You also do not have to restart the app if there was no data at startup. The app now detects the controller when the first data arrives, and an emulated iAqualink device operates again when its data comes back.

- **Pumps, heaters, chlorinators, and lights keep the same device ID after a restart.** Before, only the aux circuits had a fixed ID. Without `--equipment-cache-file`, the other devices got a new random ID at each start. A paired Matter controller thus showed them as new accessories, and saved API IDs did not operate. The ID now comes from the type and the panel label of the device. An existing equipment cache keeps its IDs. There is no effect on Home Assistant entities.

### Security

- **The Docker image installs the Ubuntu security updates that are newer than its base image.** This corrects five High vulnerabilities in glibc and in the `passwd` and `login` packages of the base image.

- **The app now uses OpenSSL 3.6.5, and not 3.6.3.** This includes the OpenSSL security releases of 25 August and 29 September 2026, in which the most severe vulnerability is High. The other C++ libraries are the versions of 27 October 2026, which include Boost 1.92, SQLite 3.54.1, async-mqtt 10.3.1, and Tracy 0.14.1. A profiling build now requires the Tracy 0.14.1 tools.

- **An old `--api-auth-token` stops working when you remove the option.** With `--auth-mode enabled`, the first start with the token saved it as an administrator key, and that key kept working after the option was removed. The app now removes the key at the first start without the option. If a client still uses that token, create an API key for it before you remove the option.

## [0.17.0-beta.2] - 2026-10-13

### Added

- **The chlorinator's last known Pool/Spa targets survive a restart, and say so.** The configured targets can only be read by scraping a menu page, so after every restart the dashboard showed "not reported yet" until the startup crawl had walked there (minutes, and longer when the OneTouch emulator was slow to be recognised). The equipment cache now keeps them and restores them on start, marked as last known: the dashboard shows "Last known targets - waiting for the panel to confirm" (and "last known" beside the Detailed view's target), because the panel may have been changed since the app last ran. A target turns live per body as it is re-read from the panel or set from this app. The chlorinator object gains `setpoints_cached` (REST `chemistry.chlorinator` and the pushed `ChemistryUpdate`); see [docs/usage-and-api.md](docs/usage-and-api.md).
- **The About page now states the licence and copyright, and lists everything the web UI includes from other projects.** About shows the application's licence (GNU General Public License v3.0, naming `LICENSE.txt`, with a link to the source code) and its copyright line, and a new **Licences** section lists the bundled fonts (Bricolage Grotesque, Hanken Grotesk, Noto Sans Arabic, Noto Sans Hebrew), the vendored scripts (Alpine.js, Chart.js, chartjs-adapter-date-fns with the date-fns it bundles, QRCode.js) and the Feather icon paths, each with its version, copyright line and licence, and the full SIL Open Font License and MIT texts one click away. The list is rendered from a single data file, `assets/web/scripts/config/third-party-notices.js`, and an e2e test fails if a vendored file or declared font family has no entry. The new strings are machine-drafted in the eight non-English catalogues. See [docs/usage-and-api.md](docs/usage-and-api.md#about-licence-and-third-party-notices).

### Changed

- **The English source text uses British spelling throughout.** "Power centers", "catalogs", "Deserialize" and "Utilization" (Serial Port and Bandwidth) are now "Power centres", "catalogues", "Deserialise" and "Utilisation", matching the "colour" and "centre" already used elsewhere in the catalogue. The other catalogues are unchanged. See [docs/i18n.md](docs/i18n.md#key-conventions).

### Fixed

- **The chlorinator target sliders no longer freeze for up to 45 seconds after pressing Set.** 0.17.0-beta.1 held every control on the tile, sliders included, until the panel's change was seen on the wire. With the filter pump off or the cell idle the wire reads 0 whatever was requested, so that confirmation never came and both rows stayed unresponsive for the full timeout. Dragging a slider sends nothing, so the sliders now stay adjustable throughout (they are held only while a request is actually in flight); **Set** and **Boost** are still held while the panel applies a change, since a second set mid-change is refused. When the wire cannot confirm a set (cell idle, or the other body), the hold now ends after about 25 s - one menu walk - instead of 45 s, and a command request that never answers is abandoned after 15 s rather than leaving the controls held indefinitely.
- **A chlorinator target changed at the panel or in iAqualink now reaches the dashboard in seconds, not up to five minutes.** The configured Pool/Spa % can only be read by visiting the Set AquaPure menu page, so a change made outside the app stayed invisible until the next periodic re-scrape (default 300 s), and the dashboard - and the comparison **Set** is enabled by - showed a target the panel no longer held. The live output frame the panel sends about every 0.4 s does carry what it is currently commanding, so when that disagrees with the target the app is showing for about two seconds running (and the app did not just set it itself) a re-scrape is now requested immediately. It is one request per distinct disagreement and at most one a minute, and it still waits for the menu to be free, so it never interrupts a change in progress. The wire value is used only as the signal to go and look; the scrape stays the single source of the configured target. The previously undocumented `--chlorinator-setpoint-refresh-interval` is now in [docs/configuration.md](docs/configuration.md).

## [0.17.0-beta.1] - 2026-10-13

### Added

- **Home Assistant add-on diagnostics: `log_to_file` and `log_channels`.** The add-on's Log tab keeps a short window, its text lines carry no clock time, and the only verbosity control was a global `debug` that scrolls the per-frame serial/protocol channels past that window in seconds. `log_to_file` additionally writes a rotating, size-bounded (about 50 MiB) JSON-lines log with a timestamp on every record to the add-on's config folder (`logs/`, next to the captures), while the Log tab stays readable text. `log_channels` takes a comma-separated `channel=level` list (for example `devices=debug,navigation=debug`) and maps it onto the app's `--loglevel-<channel>` flags, so one area can be raised without turning everything to debug; an unknown or repeated entry is skipped with a warning rather than failing the start. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md#debugging-a-live-add-on).
- **`--log-file-format text|json`.** Sets the file sink's record format independently of `--log-format`; when unset the file follows `--log-format`, so existing configurations are unchanged. See [docs/configuration.md](docs/configuration.md).

### Changed

- **"Accepted new HTTP connection" is logged at Debug instead of Info.** Every poll, watchdog probe and UI refresh opens a connection, which made up roughly 80% of the Info lines in a live add-on and pushed operational records out of short log windows such as the Supervisor's tail.
- **A change to the chlorinator now also triggers an on-change MQTT publish.** The chlorinator's state is checked once a second and again immediately after a successful set, so a change made at the panel or in iAqualink reaches Home Assistant promptly instead of at the next periodic publish.

### Fixed

- **The dashboard's chlorinator target no longer goes stale after a change, and Set no longer invites a second click mid-change.** The chlorinator's setpoints, output and health were only ever learned by the web UI from a REST fetch (page load, route change, or the WebSocket-down fallback) because `ChemistryUpdate` carried only pH, ORP and salt, and none of the writers of that state announced a change. After a set from this app, the panel or iAqualink, an open dashboard kept the old target and disabled **Set** for the value the panel no longer held ("still 75%, can't set 75"), even though the command had reached the chlorinator. `ChemistryUpdate` now also carries the chlorinator object when it changes (the same shape as `chemistry.chlorinator` in `GET /api/equipment`; `null` means it is gone). The control holds while the panel applies a set, which takes roughly 10-20 s of menu walking, confirms from the wire value or reports "Sent - awaiting panel" after a timeout, and shows a refusal reason such as "still being applied" inline beside the control instead of relying on a toast that is easy to miss. See [docs/usage-and-api.md](docs/usage-and-api.md).
- **The filter pump no longer shows no status (and the app no longer reports it off) in the Home Assistant add-on while the panel lists it as running.** The add-on always enables the equipment cache, which persisted only a device's id, label, type and body, so a restored "Filter Pump" lacked its filter-circulation role. Lookups by that role found nothing, so both the OneTouch Equipment Status handler and the iAqualink main-status handler built a replacement pump, the device graph rejected it as a duplicate (same type and label), and they then updated an empty list - silently and permanently, across restarts. The restored pump is now adopted and the cache persists `pump_type`; an existing cache file heals on the first start. This also restores the chlorinator's "waiting for the filter pump" reason, which depends on knowing the pump state.
- **The published salt reading no longer strobes between 2900 and 4000 ppm.** A borderline cell reports 2900 ppm / Low Salt for most frames with short 4000 ppm / OK bursts. On a 33-minute capture the published value flipped 62 times with the median-of-5 window (each flip a chemistry event to the UI, MQTT and history); a 31-frame window (about 13 s) left only the two genuine, sustained changes. The chlorinator health flag already had an asymmetric dwell and is unchanged.

## [0.16.0-beta.1] - 2026-09-04

### Added

- **Lights are now published to MQTT and Home Assistant, read-only.** A light here is the separate RS-485 colour-light controller discovered by snooping its status messages (not the aux relay that switches it, which was already published and remains what you automate against). Each light publishes a status sensor, a derived on/off binary sensor, and a `light_mode` sensor; no command topic is registered, since a light carries no hardware aux id and every actuation path (serial adapter, IAQ, OneTouch) can only resolve `MappingFailed` for one. See [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md).

### Fixed

- **A light's on/off state now reaches the HTTP API, and lights are correctly reported as not controllable.** `GET /api/equipment/buttons[/{id}]` tracked a light's status internally but never surfaced it, and separately advertised every light as `controllable:true` even though actuating one always fails (a light is a distinct colour-light controller, not the aux relay that switches it, and has no way to be driven). Lights now report their `status` alongside the rest of the auxiliary family and join the chlorinator and unknown-type devices as `controllable:false` — visible and read-only, not hidden and not a broken toggle. See [docs/usage-and-api.md](docs/usage-and-api.md).
- **Two device accessors no longer answer differently depending on how you are holding the device.** `DeviceId()` on the Jandy and Pentair device classes, and `IsRunning()` on the Pentair variable-speed pump, each declared a name that already existed in a base class without overriding it. Which one ran was decided by the static type of the reference in hand, not by the object, so the same device could report a different identity through a base-class reference. `DeviceId()` is now a proper override, and the pump's accessor is renamed to `IsPumpRunning()` to separate "the motor is running" from the watchdog capability's unrelated "the watchdog is running" - the compiler found two test call sites that had been resolving to the wrong one of the two.
- **A spa spillover on AUX 3 is recognised again (and AUX 1 is no longer mistaken for a cleaner).** The Serial Adapter asks the panel for its `OPTIONS` value, which is a bit-mask of the Power Center's S1 option DIP switches — S1 #1 puts the pool cleaner on AUX 1 and S1 #3 puts the spa spillover on AUX 3, and a panel so configured returns an error if either relay is polled by its raw device id. The whole byte was being collapsed into the single "has cleaner" flag, so *every* other option read as off: the spillover rewrite could never fire for any panel, while any non-zero options byte falsely rewrote the AUX 1 poll. On a spillover panel (options byte `0x04`) the two were exactly inverted. The byte is now decoded bit by bit, so AUX 1 is polled as `CLEANR` and AUX 3 as `SPILLOVER` only when the panel actually says so.
- **Shutting down can no longer abort the process on a failed diagnostic log.** The destructors of the network serial port, the serial recorder, the iAQ and OneTouch device drivers, and the per-device message slots wrote a formatted "tearing down" log line (and ran their own teardown) without any guard. C++ terminates the whole process if an exception leaves a destructor, so an out-of-memory or formatting failure during the final log message at shutdown — or during a device being dropped and recreated on the bus — would abort instead of exiting cleanly. Those teardowns now swallow such failures, matching the other guarded destructors in the app. The serial recorder also drops its relaxed-ordering atomics in favour of the sequentially-consistent defaults.

## [0.15.0-beta.1] - 2026-09-03

### Added

- **Force an auxiliary to be treated as present or absent, overriding live detection.** Detection is evidence-driven and normally self-corrects, but it has no manual override: a relay that never replies on the wire never gets a device, and a misdetected phantom has no "undo" short of hand-editing the equipment cache. The Settings page's Device Names card now has two tabs — **Your devices** (unchanged, plus a "Forced · not seen" badge and Undo for anything you've forced that the bus hasn't independently confirmed yet) and **Other aux slots**, grouped by power centre and bounded to the detected panel's own slots by default (up to 32 addressable slots exist across four power centres, so an 8-relay panel isn't buried under 24 that will never apply). Forcing an aux **present** synthesizes a real device with no wire evidence and reconciles it into REST, WebSocket, MQTT, and Home Assistant discovery like any other; forcing **absent** removes it and suppresses recreation on the next reply. The override survives a restart. New routes: `GET`/`PUT /api/equipment/aux-slots[/{aux_id}]`; persisted under the existing `PUT /api/preferences` as `aux_presence_overrides`. See [docs/usage-and-api.md](docs/usage-and-api.md).
- **Clear every auto-detected auxiliary and re-run discovery from Diagnostics.** A new **Auxiliary Discovery** card offers a confirm-gated **Clear & rediscover**: it drops every auto-detected aux (anything you've forced present is left alone), resets the detected panel model to unknown, and starts a fresh discovery crawl — a way to recover from a bad detection state without restarting the app or touching the equipment cache by hand. New routes: `GET`/`POST /api/diagnostics/aux-rediscovery`. See [docs/usage-and-api.md](docs/usage-and-api.md).

### Fixed

- **A repeated equipment command no longer fails with a false "Service Unavailable".** Setting the chlorinator output (or toggling a device, changing circulation/heater/setpoint mode, driving the iAQ page UI, or writing a controller schedule) walks the panel's menu over several RS-485 poll cycles, so it takes real wall-clock time to land. A second request for the same command arriving while an earlier one was still mid-walk found every controller reporting it could not act *right now* and, unable to tell "busy" from "no controller exists at all", answered `503` (or, on `/api/equipment/setpoints`, a flat `500` for *any* dispatch failure) — indistinguishable from the equipment link being down or a server bug, even though the first request's write was still in flight and would go on to succeed. These paths now report a distinct, transient outcome (`409 Conflict`, with a plain-language reason on the chlorinator and setpoints routes) so a caller knows to retry shortly rather than read it as a hard failure; the web UI's chlorinator tile and setpoint controls surface that reason in a toast instead of a bare unexplained rejection.

## [0.14.0-beta.1] - 2026-09-01

### Fixed

- **Phantom auxiliaries no longer appear.** Auxiliary discovery had no check that a relay actually exists: anything that looked like an auxiliary — a status reply, or a labelling page the controller offers for every slot it *could* have — became a device, so a single-power-centre panel (an RS-8 Combo has seven relays on one centre) could grow a full set of "Aux B1" … "Aux D8" entries, which then reached the web UI, MQTT and Home Assistant discovery and persisted in the equipment cache. Discovery is now bounded by the model **the panel itself reports**, and relays outside it are removed on the first version-page scrape (so an existing cache is cleaned up too). A relay carrying a name you assigned is never removed, even if it falls outside the model's span, and the shared "Extra Aux" relay (which belongs to no power centre, and which a live capture confirms the panel does report) is left alone.
- **Setting the chlorinator output works again — and fast.** The iAQ (AqualinkTouch) accepted every chlorinator command unconditionally and fired a fixed sequence of page-button presses, assuming the AquaPure page always opened from the same index. The panel lays each page out from the installed equipment, and the panel's Menu/Back key is *one* button whose meaning depends on the screen it is pressed from, so those presses could land anywhere — while the iAQ still reported success, so the command dispatcher never fell back to a controller that could reach the setting, and the dashboard showed a target the panel never received. The iAQ now walks to the AquaPure page **verifying each hop**, resolves the Pool/Spa row **by its on-screen label**, and submits the value **absolutely** — where the OneTouch route can only step it 5% per key press. If the panel's menu has no AquaPure entry, it says so and defers to the OneTouch instead of guessing a button. Every write goal now also blocks the others, so two page walks can no longer interleave on the shared command channel.

### Changed

- **Pool and spa chlorinator outputs are now set independently.** The panel holds a **separate** output setpoint for each body — you can run the spa at 70% while the pool sits at 40% — but the app only ever wrote one of them, and which one depended on who serviced the command: the OneTouch always drove the pool row, while the iAQ path guessed from whichever body happened to be circulating. Setting "the" chlorinator percentage could therefore change the wrong body, or look like it did nothing because the value shown belonged to the other one. The body is now part of the command everywhere:
  - `POST /api/equipment/chlorinator` takes an optional `body` (`Pool` | `Spa`), defaulting to `Pool` — the body the single-value form always drove, so existing callers are unaffected.
  - MQTT gains `command/chlorinator/pool/percentage` and `command/chlorinator/spa/percentage`; the existing `command/chlorinator/percentage` keeps working and still means the pool.
  - Home Assistant gains a **Spa Output** number beside the existing setpoint control, now named **Pool Output**. That control also had its value template corrected — it read the *instantaneous* output, so it snapped back to 0 whenever the cell was idle instead of showing the configured target. It keeps its identity, so existing dashboards and automations survive.
  - The dashboard shows one target slider per body on a dual-body system, each with its own Set.
- **Home Assistant add-on: captures now land somewhere you can reach.** The add-on passes `--capture-directory /config/captures`, i.e. its own `app_config` map — `/app_configs/aqualink_automate/captures` on the host (`/addon_configs/…` before Supervisor 2026.07), browsable with the Samba or File editor add-ons. Previously a capture was written inside the container, lost on restart or update, and retrievable only with `docker cp`. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md).

### Added

- **The SWG tile explains a 0% reading.** The reported output is the *instantaneous* one and is 0 whenever the cell is idle, which read as "off or broken" even when the chlorinator was configured, healthy, and simply waiting for the filter pump. The dashboard now captions the reading with the reason — "Idle — filter pump off", "Idle — no water flow", "Turned off", and so on. The reason is derived server-side and published as `generating_reason` on `GET /api/equipment` and on the MQTT device topic, with a matching **Output State** sensor (and a **Target %** sensor) in Home Assistant, so automations can act on it instead of guessing from the percentage. See [docs/usage-and-api.md](docs/usage-and-api.md) and [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md).
- **Captures can be downloaded from the web UI.** The Diagnostics page's **Serial Recording** card now lists the captures already on the server (name, size, timestamp) and gives each one a **Download** button, backed by `GET /api/diagnostics/recording/captures` and `GET /api/diagnostics/recording/captures/{filename}`. Retrieving a capture no longer needs a shell on the host. The download route reuses the recording route's path jail, so it can only ever serve a capture out of the capture directory; captures over 64 MiB are refused (copy those from the directory directly). See [docs/RECORD_REPLAY.md](docs/RECORD_REPLAY.md).
- **`--capture-directory`** sets where on-demand captures are written and served from (default `captures`, relative to the working directory — unchanged for existing installs). `--record-serial` is unaffected; its path is still used as given. See [docs/configuration.md](docs/configuration.md).

### Security

- The capture-filename jail now also rejects **control characters and quotes**, which would otherwise have been echoed into the download's `Content-Disposition` header (CR/LF being header injection). Path separators, drive letters, leading separators, `..`, and non-`.cap` extensions were, and remain, rejected.

## [0.13.0-beta.1] - 2026-08-18

### Added

- **Home Assistant companion package.** A ready-to-use bundle for the app's Home Assistant integration — nine automation blueprints, a script blueprint, a helpers package, and a pre-built dashboard — so you no longer have to hand-build entities and automations from the MQTT discovery payloads. Includes:
  - **Activity scenes** — a script blueprint (equipment/timer/boolean/dark-only-lights) plus an auto-off automation that fires when its timer finishes.
  - **Spa readiness** — an Off/Warming Up/Ready sensor (with a `percent_ready` attribute) plus a "spa ready" notification blueprint.
  - **A showcase dashboard** — an alternative, HACS-styled layout (button-card/card-mod/layout-card/mushroom/bar-card) for installs that already use those custom cards.

  Get it three ways:
  - **From your running instance** at `/homeassistant/` (through add-on ingress too) — matches the exact version you're running and needs no GitHub reachability, useful for air-gapped or LAN-only installs.
  - **From the repository** (tracks `main`) or as a version-pinned, signed release bundle.
  - **Installed automatically by the add-on** — enable the opt-in **Install companion package** option (off by default, since it reaches into Home Assistant's own `blueprints/` folder rather than just the add-on's own storage) and blueprints sync in on every start/update.

  See [docs/homeassistant-companion.md](docs/homeassistant-companion.md).

### Changed

- **BREAKING: the project moved from `iainchesworth/aqualink-automate` to the `iainchesworthlabs` GitHub organization.** Every published distribution channel moved with it and the old locations will **not** receive further updates:
  - **Docker / GHCR images**: `ghcr.io/iainchesworth/aqualink-automate` → `ghcr.io/iainchesworthlabs/aqualink-automate` (same for the Home Assistant add-on wrapper images, `.../homeassistant-{amd64,aarch64}`). Update your `docker run`/`docker compose` image reference.
  - **APT/DNF package repositories**: hosted at `iainchesworthlabs.github.io/aqualink-automate/apt` and `/rpm` (was `iainchesworth.github.io/...`). Re-run the install script from [docs/INSTALL.md](docs/INSTALL.md) (or `cicd/repo/install-apt.sh` / `install-dnf.sh`) to point your existing `sources.list`/`.repo` entry at the new host.
  - **Home Assistant add-on repository**: add `https://github.com/iainchesworthlabs/aqualink-automate` as the add-on repository in the Supervisor; remove the old `iainchesworth/aqualink-automate` entry.
  - **Documentation site**: now published at `iainchesworthlabs.github.io/aqualink-automate`.
  - Git remotes: GitHub transparently redirects `git clone`/`fetch`/`push` against the old `iainchesworth/aqualink-automate` slug, but update your remote URL when convenient.

## [0.12.0-beta.9] - 2026-08-07

Home Assistant add-on maintenance release — no changes to the core application.

### Fixed

- **Add-on storage map renamed `addon_config` → `app_config`**, following the Supervisor's add-ons→apps rename. This silences the deprecation warning the Supervisor logged on every store refresh ("uses legacy map type 'addon_config'; use 'app_config' instead."). Same mount, same paths — but the add-on now needs Supervisor 2026.07.1 (2026-07-08) or newer; an older Supervisor will not list or update the add-on until it self-updates. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md).

### Changed

- Dependency updates: Matter bridge (matter.js group) and Playwright test tooling (Dependabot).

## [0.12.0-beta.8] - 2026-07-12

More Home Assistant add-on fixes from real install testing — no changes to the core application.

### Fixed

- **Manual MQTT mode is configurable again.** The broker fields (`mqtt_host`, `mqtt_username`, `mqtt_password`) are now shown in the options form. Home Assistant hides optional fields that carry no default, so `mqtt_mode: manual` previously offered nowhere to enter the broker. The add-on now also fails fast with a clear message if the host is left blank in manual mode. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md).

### Changed

- **Jandy emulation defaults to `auto`.** `jandy_device_type` now defaults to `auto`, standing up the app's full default device set (OneTouch + IAQ + Serial Adapter) instead of forcing a single OneTouch device — the previous default suppressed IAQ status and Serial Adapter commands. Choose a specific type to restrict emulation to one device; `jandy_device_id` becomes an optional per-type bus-address override (blank uses the type's default, e.g. OneTouch → 0x41).

## [0.12.0-beta.7] - 2026-07-09

Further Home Assistant add-on refinements from real install testing — no changes to the core application.

### Fixed

- **The serial field is visible again.** beta.6 made the serial field optional, which Home Assistant hides from the options form. Serial configuration is now a required **Serial protocol** selector (`usb` / `rfc2217` / `rawtcp`) plus the device or address (`serial_port`), both always shown. `plain` is dropped — it is the same transport as `rawtcp`. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md).

### Added

- **Automatic Home Assistant device identity.** The add-on generates a stable, unique device identifier on first start and persists it under `/data`, so your equipment stays the **same** Home Assistant device across restarts and updates — no `ha-device-id` to configure.

## [0.12.0-beta.6] - 2026-07-09

Home Assistant add-on refinements from the first real install testing — no changes to the core application. The add-on manifests also moved to the repository root (Home Assistant reads a custom repository from the root).

### Changed

- **Home Assistant add-on usability + schema conformance.** The serial connection collapses to a single auto-detecting field (a device path or a `host:port`); MQTT TLS gains certificate options (via the `/ssl` share); the internal/direct port moves to `8099`; a read-write `addon_config` mount is added; and the manifest is brought in line with the current Home Assistant "apps" schema — modern `map` syntax, no defaults on optional fields, and `BUILD_VERSION` in the Dockerfile in place of the deprecated `build.yaml`. See [docs/homeassistant-addon.md](docs/homeassistant-addon.md).

## [0.12.0-beta.5] - 2026-07-08

The first release of the **Home Assistant add-on**. This is a pre-release intended for testing the add-on on real Home Assistant OS.

### Added

- **Home Assistant add-on.** Aqualink Automate can now be installed as a Home Assistant add-on on Home Assistant OS / Supervised — the Supervisor runs and manages the container, so there is no Docker to operate by hand. Highlights:
  - **Install & configure from a form.** USB-RS485 (device picker) or serial-over-ethernet, and **zero-config MQTT** that auto-discovers the Home Assistant broker (entity discovery on by default). Every option has a localised label and help text.
  - **Web UI via ingress** — in the sidebar, behind Home Assistant's login, not exposed on the LAN — plus an opt-in direct LAN port (with an optional built-in login) for cases like a wall tablet.
  - **Defers to Home Assistant by default** — the app's own auth, history, and scheduler are off, using Home Assistant's login, Recorder, and automations instead; each is an opt-in toggle.
  - **Two channels** — *Aqualink Automate* (stable) and *Aqualink Automate (Edge)* (tracks the newest pre-release) — installed from **prebuilt per-arch images** (`aarch64` + `amd64`), so installation is a quick download.
  - A **liveness watchdog** restarts the add-on if the app stops responding. A tailored AppArmor profile ships staged for validation.

  See [docs/homeassistant-addon.md](docs/homeassistant-addon.md).

### Changed

- **Web UI is now base-path aware.** The UI derives its base prefix from the document location (it uses hash routing) and rebases API, WebSocket, and asset URLs onto it, so it works both when served at the site root and under a path prefix such as Home Assistant ingress. No change to how it behaves when served directly.

## [0.12.0-beta.4] - 2026-07-07

A release-integrity update: release artifacts now carry verifiable build provenance and optional signatures, and the codebase gains a broad compile-time (`constexpr`/`consteval`) pass. No functional or configuration changes.

### Added

- **Verifiable release provenance.** Every release package and the Docker image now ships with a keyless [build-provenance attestation](https://docs.github.com/actions/security-guides/using-artifact-attestations) (SLSA provenance, signed via Sigstore using the release workflow's OIDC identity) and an SPDX SBOM attestation, so anyone can confirm a download was built by this repository from a specific commit — not swapped for a poisoned build. Verify with `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate` (or `oci://…` for the image). Release binaries are additionally GPG-signed (detached `.asc` per file plus a signed `SHA512SUMS`) when the project signing key is configured. See [SECURITY.md > Verifying build authenticity](docs/SECURITY.md#verifying-build-authenticity).

### Changed

- **Compile-time hardening (`constexpr`/`consteval`).** A codebase-wide sweep made pure in-header functions, constants, and small value types (device identifiers, restart timeouts) `constexpr`/`consteval` where sound, shifting more work to compile time. No behaviour change.

## [0.12.0-beta.3] - 2026-07-06

A robustness and supply-chain hardening release: the protocol and input parsers are now continuously fuzz-tested, a scheduling API crash on malformed input is fixed, and the CI/build posture is tightened. No new features, and no configuration changes.

### Fixed

- **Malformed schedule requests no longer crash the handler.** Posting a controller-schedule request whose JSON fields had the wrong type could throw out of the parser; the request now fails cleanly with a validation error instead.

### Changed

- **Fuzz testing of the wire protocol and input surfaces.** New libFuzzer harnesses continuously exercise the RS-485 Jandy/Pentair message decoders and the untrusted input parsers (schedule/web-API JSON, config file, WebSocket and MQTT payloads, query strings, JWTs, durations, and `.cap` replay files), guarding against crashes on hostile or corrupt input. No behaviour change for well-formed data.
- **Supply-chain and repository hygiene.** CI GitHub Actions are pinned by commit SHA with least-privilege `GITHUB_TOKEN` permissions (OpenSSF Scorecard posture), committed third-party binary tools were removed in favour of documented downloads, and per-developer IDE/editor configuration is no longer tracked.

## [0.12.0-beta.2] - 2026-07-06

A stabilization and code-health release: user-facing bug fixes alongside a large internal quality pass and two device-class refactorings. No new features, and no configuration changes.

### Fixed

- **Temperature values display the degree symbol correctly.** A build-toolchain quirk could render `°` as the literal text `u{B0}` (e.g. `22u{B0}C`) in temperature readouts and Home Assistant discovery payloads; temperatures now show `22°C` on every platform.
- **Diagnostics shows human-readable system-board and pool-configuration labels** instead of raw internal codes.
- **Spa-switch assignment no longer proceeds while the device is in a fault state**, avoiding a spurious assignment.
- **Controller schedule times parse reliably around midday/midnight.** The 12-hour AM/PM time parser used an uninitialised flag, so the 12 AM / 12 PM edge cases could be misread.
- **Body-of-water detection is consistent** across the controller's Version and StartUp pages.
- **Web UI polish.** The heater card's applied/rejected chip is vertically centred on desktop, and the equipment-stats WebSocket no longer logs a spurious "closed before established" message to the browser console.

### Changed

- **Internal code-health pass — no behaviour change.** Over 1,100 static-analysis findings were resolved across the codebase (modern C++ idioms, explicit lambda captures, `const`-correctness, narrowed exception handling, reduced function complexity), with the full test suite green throughout.
- **Device-handler decomposition.** The two largest device classes (`OneTouchDevice`, `IAQDevice`) were split into smaller, composable, unit-testable collaborators. No functional change.
- **CI builds the Windows leg on Visual Studio 2026** (MSVC 14.5x), matching the local development toolchain.

## [0.12.0-beta.1] - 2026-07-05

The scheduling and responsive-UI release. Aqualink Automate can now read, write, and manage the pool controller's own built-in RS-485 schedules alongside its richer app-level schedules in one unified view, and the entire web interface reflows for phones and tablets — a bottom tab bar, tap-tile equipment controls, and consolidated cards on small screens — while the desktop layout is unchanged.

### Added

- **Two-tier scheduling — the controller's own programs, first-class.** Aqualink Automate now decodes the schedules programmed into the Jandy controller itself (read from the IAQ Program page) and shows them alongside app-level schedules in one unified list and 24-hour timeline, each tagged with a per-source group badge. The controller tier is the resilient, always-works baseline; the app tier stays the rich, flexible one.
- **Write controller schedules over RS-485.** Create and delete the controller's built-in programs directly through an IAQ page-navigation write state machine (with the edit path for existing programs decoded), exposed as `POST` / `DELETE /api/controller/schedules`.
- **Promote an app schedule to the controller.** A feasibility constraint-checker validates whether an app schedule fits the controller's limited program model (A/B groups; all-days / weekdays / weekends / single-day), and a one-click **Promote to controller** action pairs an app on/off schedule into a controller span (`POST /api/schedules/{uuid}/promote`).
- **Responsive mobile + tablet web UI.** The single web app now reflows across three viewport bands with an adaptive navigation pattern: a fixed **bottom tab bar** on phones (secondary destinations behind a grouped **More** sheet with icons and toggle switches), a **hamburger drawer** on tablet portrait, and the full **inline navigation** on desktop. On phones the dashboard reorders around what you act on most — a condensed Pool/Spa/Air header, equipment as **tap-tiles**, a consolidated water-chemistry card, and heater rows with the setpoint steppers folded in — and the dense **Diagnostics** page collapses to its essentials behind a "Show advanced diagnostics" disclosure. iPad portrait and landscape get dedicated layouts. The desktop layout is unchanged, and dark mode and right-to-left are carried through every breakpoint.

### Fixed

- **Phone views no longer hide their last card behind the tab bar.** A CSS specificity bug (`.app-container` overriding a bare `main` selector) silently zeroed the bottom-clearance padding, so the final card on Settings, About, and other views scrolled under the fixed tab bar.

## [0.11.0-beta.2] - 2026-07-04

A translation-polish release for the internationalized web UI: device operating-state labels and every user-visible number now localize correctly in all nine languages. Bug fixes only — no behavior or configuration changes.

### Fixed

- **Device operating-state labels are now translated.** The diagnostics device cards displayed raw catalog keys (`devcard.op_state_normal`, `…_fault`, `…_not_present`, and four more) instead of readable text; all seven states now render in every language.
- **Numbers localize consistently across the interface.** Temperatures, setpoints, chemistry readings, the chlorinator output, diagnostics counters, and schedule times now all format through the locale-aware formatter. Right-to-left locales such as Arabic render Eastern Arabic-Indic digits everywhere — previously the dashboard chlorinator output and several counters showed Western digits regardless of the selected language.

## [0.11.0-beta.1] - 2026-07-03

The authentication and internationalization release. Aqualink Automate gains a full optional identity system (first-run admin setup, username/password sign-in, roles-free attribute-based access control, guest mode, and a users/groups/API-keys admin UI), and the entire web interface is now translatable, shipping in nine languages with full right-to-left support. Under the hood, a redesigned logging subsystem adds file and JSON logs plus platform-native sinks, the app can run as a managed Windows service, and temperature reporting is now honest about stale or missing readings. Authentication is off by default, so existing installs are unaffected until you turn it on.

### Added

- **Optional identity system.** `--auth-mode enabled` requires sign-in: a first-run wizard creates the initial administrator, then users log in with a username and password (argon2id-hashed). Off by default — the app behaves exactly as before.
- **Attribute-based access control (ABAC).** Fine-grained entitlements resolved through person → group → entitlement, with a default-deny policy engine enforcing every request server-side. No fixed roles.
- **Administration UI.** Manage users, groups, entitlements, API keys, and active sessions, with a full password lifecycle (change/reset and session revocation).
- **Guest mode + kiosk PIN.** An administrator can grant anonymous visitors a read-only Guest scope for wall-panel/kiosk use, with locked controls that a kiosk PIN can elevate.
- **Sessions and sign-in methods.** Local accounts, API keys, and a stateless JWT session model (login/refresh/logout); session revocation propagates immediately to live WebSocket connections. An in-app OIDC framework is scaffolded.
- **Per-user preferences.** Temperature units, theme, accent, and chemistry bands are stored per user when signed in.
- **Internationalization.** The web UI is fully translatable and ships with English, German, Spanish, French, Arabic, Hebrew, Japanese, Chinese, and Yiddish catalogs. Arabic, Hebrew, and Yiddish render with a fully mirrored right-to-left layout and vendored per-script fonts. Numbers, temperatures, digits, and durations format per locale; API errors and alert details are translated from structured payloads.
- **File and JSON logs.** A rotating file sink (`--log-file`) and a structured JSON log format (`--log-format json`) alongside the console.
- **Platform-native log sinks.** journald on systemd Linux, the Apple unified log on macOS, and the Windows Event Log, selected automatically or via `--log-sinks`; the security-audit trail is now a separate durable subsystem.
- **Run as a managed Windows service.**
- **Honest stale/missing temperature display**, backed by a new `temperature_stale` alert condition.

### Changed

- **Temperature display units flow everywhere** — the display-units preference is honored by the dashboard, the Trends chart, and MQTT / Home Assistant setpoint entities.

### Fixed

- **WebSocket authentication under the identity system** — the token now rides the WebSocket subprotocol, since browsers cannot set an `Authorization` header on the upgrade.
- **Pool temperature no longer reports the heat setpoint** as the water temperature.
- **Several GCC/Clang-only memory bugs** surfaced by full multi-platform CI (a preferences use-after-free, a JSON container that initialized as an array, and two static-teardown heap corruptions); Windows was unaffected.
- **Idle WebSockets stay alive** through reverse-proxy timeouts.
- Numerous i18n and web-UI polish fixes (viewport-clamped alerts dropdown, synchronous locale load at boot, Matter commissioning-QR scaling, settings-view auth timing).

## [0.10.0-beta.1] - 2026-07-02

A major release headlined by a complete redesign of the web interface on a new "calm-premium" design system, plus a unified Schedules view, a net-new Detailed system view, and user-selectable theming. Under the hood the latency tracker gains a rolling 900-second window. All additions are backward-compatible.

### Added

- **Completely redesigned web UI.** Every view — the app shell (navigation, status, connection chip, alerts dropdown), the dashboard hero and controls (gauges, equipment, heater, SWG), the shared card system and primitives, Trends, Settings, Schedules, Diagnostics, and About — has been rebuilt on a new calm-premium design-token foundation for a consistent, modern look, including redrawn 270° chemistry gauge rings.
- **Appearance settings.** A new Settings panel lets you switch between light and dark themes and choose an accent colour; the choice is remembered locally.
- **Unified Schedules view.** The Schedules page now presents the app's schedules alongside the controller's internal schedules in a single merged list and 24-hour timeline, flagging overlapping entries as conflicts.
- **Net-new Detailed view.** A new live system-state view surfaces per-subsystem cards — heating, SWG output/target, pump rows, system status, started/uptime, and heat source — at a glance.
- **System Health panel in Diagnostics.** Diagnostics gains a dedicated System Health panel.
- **Offline fonts.** The Bricolage and Hanken typefaces are now vendored locally as woff2, so the interface renders correctly with no external network access.
- **Honest-control feedback.** Controls flash their command state so you can see that a command was sent and is being applied.
- **Rolling latency window.** The latency percentile tracker now keeps a 900-second sliding window alongside its cumulative aggregate, giving both recent and lifetime views.

### Changed

- **Diagnostics rebuilt as flat, always-visible cards** (no more accordions), with three detail modals and the bandwidth chart's left legend doubling as its series toggle.
- **Matter and Profiling moved from Diagnostics to Settings** to match the new information architecture.

### Fixed

- **About refetches the version on navigation**, fixing a startup race that could leave the version stale or empty.

## [0.9.0-beta.5] - 2026-07-01

A security-hardening release on top of 0.9.0-beta.4 that fully closes the auto-generated-key exposure only partially mitigated in beta.4, plus a version-stamping fix. No application behaviour change on a normally-configured install.

### Security

- **Auto-generated TLS key material no longer falls back to the world-writable system temp directory.** When no certificate is configured and the install tree is read-only (the common packaged case), beta.4 wrote the generated private key under the system temp directory and merely `chmod`-ed it afterward — a pattern still open to symlink/pre-creation attacks and to the reuse path trusting attacker-planted files, and still flagged by static analysis (SonarCloud S5443). The fallback now targets a **per-user private** directory instead — `$STATE_DIRECTORY` (systemd `StateDirectory`), then `$XDG_RUNTIME_DIR`, then `$HOME/.local/state` on Linux; `%LOCALAPPDATA%` on Windows — and each candidate is created owner-only (`0700`) and verified to be a self-owned, non-symlink directory before the key is written or an existing pair is reused. Another local user can therefore neither read the key nor pre-seed material the server would trust.

### Fixed

- **CI-built binaries no longer report "uncommitted changes" on the About page.** The build-time git-dirty probe (`GitWatcher`) ran a bare `git status --porcelain`, which the release build leg tripped by `chmod +x`-ing the packaging maintainer scripts (an exec-bit-only diff) and bootstrapping the `deps/vcpkg` submodule — so a clean, CI-released binary stamped itself dirty. The probe now ignores exec-bit-only changes, untracked build artifacts, and the bootstrapped submodule (so "dirty" means a tracked source file actually differs from the commit), and the packaging scripts are committed executable so the workflow `chmod` is a no-op.

## [0.9.0-beta.4] - 2026-07-01

A security-hardening and static-analysis cleanup release on top of 0.9.0-beta.3. One hardening fix to the auto-generated HTTPS key material; the remainder clears outstanding code-scanning findings with no application behaviour change.

### Security

- **The auto-generated HTTPS private key is now stored in an owner-only directory.** When no certificate is configured and the install tree is read-only, the self-signed key and certificate fall back to a world-writable system temp directory. The key file was already written `0600`, but its containing directory was unrestricted — leaving it readable by, or pre-seedable by, other local users on a shared host (the reuse-on-restart path would then trust that material). The directory holding the key is now restricted to owner-only (`0700`) before the key is written or an existing pair is trusted.

### Changed

- **Cleared outstanding static-analysis (code-scanning) findings.** A `std::optional` unwrap in the auxiliary reconciliation path — already guarded behind a helper the analyser could not see through — now carries an explicit `has_value()` check, and a `[[fallthrough]]` annotation in the Jandy startup coordinator was moved directly before its `case` label so it is recognised. No behaviour change.

## [0.9.0-beta.3] - 2026-06-30

A bug-fix and hardening release on top of 0.9.0-beta.2. Seven user-facing fixes — the Trends view and Schedules page failing to load, duplicate auxiliary devices in MQTT/Home Assistant, panel display-line rendering, reduced MQTT/WebSocket churn, cleaner numeric API output, and a Matter bridge startup crash-loop — plus build-toolchain and test-coverage hardening with no other application behaviour change.

### Fixed

- **The Trends view now loads its history graphs.** Every API request that carried a query string — most visibly `GET /api/history/series?key=…&from=…&to=…`, which every Trends chart issues — was answered `400 Bad Request` before reaching its handler: the router parsed the whole request target (path **and** query) as a URL path, and the `?` that begins a query is not a valid path character, so the parse failed. The router now parses the target as an origin-form URL and matches on the path only, so query parameters route correctly.
- **The Schedules page no longer breaks when two devices share a label.** The "Device" target dropdown keyed its options on the device label; two equipment items with the same label produced a duplicate key, which crashed Alpine's list reconciliation and took the whole schedules form down. The dropdown — which targets a device by label — now de-duplicates labels.
- **Duplicate auxiliary devices no longer appear in MQTT and Home Assistant.** A pre-stable-id cache placeholder (random UUID, generic `AuxN` label) and the live-discovered stable-id device for the same physical aux could both be published as separate entities (e.g. both `aux5` and `pool light`). The aux is now collapsed by identity at the first live touch — before its custom label is known — the identity-less placeholder is no longer persisted across restarts, and a removed or relabelled device has its now-stale retained device/state topics cleared and its Home Assistant discovery entity tombstoned. On startup the broker is reconciled against the live device set, so ghost retained topics left by a prior (buggy or differently-labelled) run are healed rather than served indefinitely.
- **OneTouch and iAQ panel screens now render as the panel intends.** The LCD rows are NUL-padded fixed-width cells; the decoder previously ran that padding through a generic sanitiser, surfacing it as literal `?` (`More OneTouch??`, `Pool Heat?OFF?`, `Home???`), and the web UI collapsed the panel's leading-space centring. The padding is now stripped, interior NUL column-separators render as spaces, and centred/right-aligned rows keep their spacing. This applies to both the OneTouch (`JandyMessage_Message`/`_MessageLong`) and iAQ (PageMessage/PageButton/TitleMessage/TableMessage) display paths.
- **Home Assistant and WebSocket consumers no longer churn on unchanged values.** Temperature/chemistry setters, per-button state, and the base device-status publisher re-fired on every (~1/sec) poll even when nothing had changed, flooding MQTT/WebSocket subscribers with identical payloads. Emits are now guarded to fan out only on a real change (values still re-stamp their timestamp for liveness).
- **Numeric API/WebSocket output is rounded to a sensible precision.** Unit conversions and float32→double promotion leaked floating-point noise into the JSON (e.g. pH `7.0999999`); temperature, pH, and bandwidth-utilisation values now snap to their real resolution.
- **The Matter bridge sidecar no longer crash-loops on startup.** The node's `serialNumber` and `uniqueId` were derived from the 52-character per-install id, overflowing the Matter `BasicInformation` 32-character limit (and the spec's "must differ" rule); node initialisation rolled back with `AggregateError: Behaviors have errors` and the entrypoint restarted the sidecar every 15s. Both identifiers are now derived as short, distinct, deterministic values, so the bridge starts and stays up.

### Changed

- **Build toolchain refreshed.** The dev/CI/runtime Docker images are rebased on Ubuntu 26.04 LTS, and the pinned CMake is bumped to 3.31.12 and Node.js to 24.
- **Expanded automated test coverage** across the state hubs, navigator, MQTT client/integration, the OneTouch device, and the history/equipment-cache services, and the documentation tree was reconciled against the codebase.

## [0.9.0-beta.2] - 2026-06-30

A bug-fix release on top of 0.9.0-beta.1. One user-facing Home Assistant fix; the remainder is build, CI, and test-coverage hardening with no application behaviour change.

### Fixed

- **Home Assistant spa-mode, clean-mode, and second-pool-heater sensors now settle to a real on/off state.** The `Spa Mode`, `Clean Mode`, and `Pool Heater 2 (TEMP2)` binary sensors rendered their JSON-boolean source through a raw `value_template`, which Home Assistant's Jinja renders capitalised (`True`/`False`) — so it never matched the lowercase `payload_on`/`payload_off` and Home Assistant logged "No matching payload found" on every circulation/temperature publish, leaving the entities stuck. The templates now coerce to lowercase `true`/`false` (and map the not-reported case to `false`).

## [0.9.0-beta.1] - 2026-06-29

A spa-control and dual-body feature release.

### Added

- **Spa control from the web UI, MQTT, and Home Assistant.** Spa controls are now **writable** — a web-UI spa-mode toggle, and MQTT/Home Assistant entities that actuate heater modes via `SetHeaterMode`. MQTT entities now respect the installed pool configuration (so they match the equipment you actually have) and surface temperature freshness/staleness. This closes the gaps for migrating Home Assistant dashboards off the Ondilo ICO / iAqualink integrations onto aqualink-automate.
- **Second pool setpoint and maintenance heating.** The panel's second pool setpoint (`POOLSP2`, shown as "TEMP2") and its maintenance-heating mode (`POOLHT2`) are now surfaced (read-only).
- **Live circulation state.** A new `CirculationUpdate` WebSocket event publishes circulation state in real time.
- **Online documentation site.** The full documentation is now rendered to GitHub Pages — served at the site root (<https://iainchesworthlabs.github.io/aqualink-automate/>) and single-sourced from the in-repo Markdown.

### Changed

- **Emulated devices are gated by firmware revision** and validated by device-id placement before being allowed "online", and spa modes are gated to dual-body systems (reserving the AquaLink-PC control-panel-4 slot).

### Fixed

- **Pool/spa setpoint writes over RSSA** now use the correct two-step ready/set (`readySP`/`setSP`) sequence, emitted in reply to the device-ready poll.

## [0.8.0-beta.2] - 2026-06-28

Build, CI, and packaging reliability fixes only — no application behaviour changes from 0.8.0-beta.1.

### Fixed

- **Relocatable Linux install tree no longer needs root.** The default config installs to an absolute `/etc/aqualink-automate/aqualink-automate.conf` (correct for the `.deb`/`.rpm`), but the relocatable `cmake --install` tree staged it with `--prefix`, which does not relocate absolute destinations — so producing the tree aborted on a non-root host (`cannot create directory /etc/aqualink-automate`). It is now staged via `DESTDIR`. The `.deb`/`.rpm` packaging was unaffected.
- **Docker image builds reliably from a cold cache.** The from-source Docker build now installs `autoconf-archive` (required to build the `libbacktrace` dependency from source) and uses a persistent vcpkg **asset cache**, so a binary-cache miss no longer re-fetches sources from GitHub — which intermittently returns a non-retryable HTTP 400 on the busy build host. The same asset cache was added to the host build.
- **End-to-end UI tests run on the current CI runner.** Bumped Playwright to 1.61.1 for Ubuntu 26.04 support.

## [0.8.0-beta.1] - 2026-06-27

### Added

- **Built-in performance profiling.** A profiling build can now be captured with Tracy, Intel VTune, or AMD uProf — selected at runtime with `--profiler` — and the app is instrumented end-to-end: the main loop is broken into per-phase zones (io / protocol / watchdogs / http / https / mqtt), with navigation, the DataHub event fan-out, and equipment updates all marked on the profiler timeline. A new **Profiling** card on the Diagnostics page (and `GET`/`POST /api/diagnostics/profiling`) shows the active backend and lets you pause and resume capture and switch backends without restarting. Previously the VTune and uProf backends never actually resumed capture; both are now fixed and verified.
- **Network-hardened "diagnostic" profiling builds.** New `*-diagnostic` build presets produce an always-attachable field/beta build whose Tracy client is compiled to listen on loopback only and to not answer UDP discovery broadcasts (`TRACY_ONLY_LOCALHOST` + `TRACY_NO_BROADCAST`), so it is never exposed on the LAN. A profiler connects over loopback or an SSH tunnel (e.g. `ssh -L 8086:127.0.0.1:8086`). See [docs/profiling.md](docs/profiling.md).
- **Origin allow-list and CSRF-header enforcement.** The previously-dormant Origin allow-list and CSRF-header checks are now wired to options — `--api-allowed-origin` (repeatable) and `--api-require-csrf-header`. Both are off by default. See [SECURITY.md](docs/SECURITY.md) and [docs/configuration.md](docs/configuration.md).

### Fixed

- **Raw-TCP remote serial no longer corrupts data.** `--rawtcp` / `--no-rfc2217` were parsed but never reached the network transport, so a "raw TCP" remote serial port always ran the RFC2217 telnet handler — mangling legal `0xFF` data bytes through IAC escaping and sending telnet negotiation the peer never asked for. Raw mode is now a transparent byte pipe with no protocol handler.
- **Colliding device names are flagged instead of silently dropped.** When two equipment labels reduce to the same MQTT/Home Assistant command-topic slug, the second device was silently left uncontrollable. The collision is now logged with a warning naming both devices and which one owns the topic, so it can be resolved by renaming one.
- **Static asset paths with redundant segments resolve correctly.** A web-UI request whose URL contained `//`, `/./`, or `/../` segments that normalize away to a legitimate in-root asset could spuriously 404. Paths are now resolved from the same normalized segments used to match them. (The path jail always held — this was a latent 404, not a traversal.)

### Security

This release folds in an end-to-end security review. All hardened behaviour preserves the historical defaults unless a network address is exposed.

- **Unique TLS certificate per install.** A shared self-signed certificate and its **private key** were previously committed to the repository and shipped in every package. That key is removed; each install now generates its own 2048-bit key and self-signed certificate on first boot (key stored `0600`, fingerprint logged).
- **Per-install Matter commissioning credentials.** The Matter bridge shipped the publicly-known matter.js example passcode (`20202021`) and discriminator, so any device on the LAN could commission the bridge and actuate equipment. Each install now generates a cryptographically-random passcode, discriminator, and unique id on first boot, persists them `0600`, and reuses them across restarts; the bridge refuses to start with the example passcode.
- **Brute-force and connection-exhaustion limits.** Failed bearer-token attempts are now rate-limited per source IP (answered `429` with `Retry-After` after repeated failures, cleared on success), and a per-IP cap limits how many simultaneous connections a single peer can hold, so one client can no longer consume the whole connection budget.
- **Serial-bus denial-of-service fixes.** A malformed spa-side-remote assignment line could throw on the serial dispatch path and kill the daemon; numeric parsing on the wire path is now non-throwing, and a process-wide exception barrier around per-message handler dispatch prevents any single throwing handler from terminating the app (surfaced as a new error counter).
- **Outbound alert webhook now verifies TLS.** The alert webhook client accepted any certificate (`verify_none`); it now performs peer and hostname verification, matching the MQTT client.
- **Smaller hardening fixes.** Reflected request targets in `405` error pages are HTML-escaped (reflected-XSS fix); malformed preferences input returns `400` instead of `500`; serial capture files are created `0600` and auto-stop at a 256 MiB cap (disk-fill DoS); broker-controlled MQTT topic strings are sanitized before logging (log-forging); and `--disable-content` is now honoured (it was parsed but never enforced, leaving the doc-root served).
- **Open-bind and weak-token warnings.** Binding a non-loopback address with no auth token now logs a loud startup warning and requires an `--insecure-no-auth` acknowledgement; weak (`<16` character) tokens are also warned. Supply tokens via a file or environment rather than the command line.

## [0.7.0-beta.1] - 2026-06-27

### Added

- **Runs on stock Raspberry Pi OS / Debian Bookworm.** The Linux `.deb`/`.rpm`/`.tgz` are now built on a glibc-2.36 base and bundle the gcc-15 C++ runtime, so they install and run on Raspberry Pi OS Bookworm (and every newer distro) on both `amd64` and `arm64`. Previously they required a too-new glibc/libstdc++ and would not even load on a stock Pi.
- **Installs as a `systemd` service.** The `.deb`/`.rpm` create an `aqualink` service account (in `dialout` for serial access), install a default config at `/etc/aqualink-automate/aqualink-automate.conf`, and a hardened `systemd` unit (enabled on boot; start it once your serial port is set). The `.tgz` ships an `install.sh` that does the same.
- **APT and DNF package repositories.** Install and stay updated with your package manager from a signed repository — `curl -fsSL https://iainchesworthlabs.github.io/aqualink-automate/install-apt.sh | sh` then `sudo apt install aqualink-automate` (and a `dnf` equivalent). See [INSTALL.md](docs/INSTALL.md).
- **Multi-arch Docker image.** The GHCR image is now `linux/amd64` + `linux/arm64`, so a Raspberry Pi pulls the arm64 variant from the same tag.
- **Raspberry Pi guide** ([docs/raspberry-pi.md](docs/raspberry-pi.md)): install, RS-485 hardware (USB adapter vs GPIO UART), udev stable device naming, the service, and troubleshooting.

## [0.6.0-beta.1] - 2026-06-19

### Added

- **Native arm64 (Raspberry Pi) packages.** `.deb`, `.rpm`, and `.tar.gz` are now built for 64-bit ARM (aarch64) alongside the existing x86-64 builds, so Aqualink-Automate installs on a Raspberry Pi (3 / 4 / 5 and Zero 2 running a 64-bit OS) and other arm64 Linux hosts. The arm64 binaries are built natively on an `ubuntu-24.04-arm` runner — not cross-compiled or emulated — run the full test suite before packaging, and the `.deb` carries the correct `Architecture: arm64`. Pick the package matching your machine (`dpkg --print-architecture` / `uname -m`). The Docker image remains `linux/amd64` only.

### Fixed

- **Matter commissioning QR code now renders.** The diagnostics page's Matter pairing QR (added in 0.4.0-beta.1) did not draw; it now displays correctly, so the bridge can be paired by scanning rather than entering the manual pairing code.

## [0.5.0-beta.1] - 2026-06-19

### Added

- **Selectable MQTT protocol version (3.1.1 or 5.0).** A new `--mqtt-protocol-version` option (config-file key `mqtt-protocol-version`; default `3.1.1`) selects whether the MQTT client speaks MQTT 3.1.1 or 5.0, so a deployment can match the dialect its broker and Home Assistant install expect. The active version is reported on `GET /api/diagnostics/mqtt`.

### Changed

- **MQTT client rebuilt on the async-mqtt library.** The hand-rolled MQTT engine is replaced by the maintained async-mqtt (Boost.Asio) library, which now owns wire framing, keep-alive, and packet encoding/decoding. MQTT 5.0 is fully supported as a result (previously 3.1.1 only). Reconnection with exponential backoff, the bounded drop-oldest publish queue, Last-Will, TLS with hostname verification, and Home Assistant auto-discovery are unchanged. Connecting, subscribing, and publishing were verified against a live broker on both protocol versions.

## [0.4.0-beta.1] - 2026-06-18

### Added

- **Spa-side remote button programming, redesigned.** Each spa-side remote (Dual Spa Switch / Spa Link) now appears as a visual keypad on its card in the *Emulated*/*Actual Devices* sections of Diagnostics, showing what every button is mapped to and its live indicator state. On an emulated remote you can press a key to act as that remote on the bus; on any remote whose button-to-switch mapping is known, you can reprogram a key's function inline — choosing only from the functions the pool controller can actually assign (the controller's own picker list). This replaces the separate spa-side section and its free-text assignment form.
- **Matter commissioning QR code.** The diagnostics page renders the Matter commissioning QR code, so the bridge can be paired by scanning rather than typing the manual pairing code.

### Fixed

- **OneTouch recovers from controller fault states.** When controller communications resume after a fault, an emulated OneTouch now returns to normal operation instead of remaining stuck in the fault state.

## [0.3.0-beta.3] - 2026-06-17

### Added

- **Chlorinator output setpoint in the web UI.** The dashboard now shows the chlorinator's *configured* output setpoint — distinct from the instantaneous generating percentage — with per-body pool and spa values where the controller reports them. The app keeps the figure current by proactively re-reading it (periodically and after a communications recovery) from the controller's Set AquaPure menu, and it is exposed on `/api/equipment` and in the OpenAPI spec.

### Fixed

- **Web-UI equipment toggles now reliably reach the controller.** Clicking an equipment button while emulating a OneTouch and/or RS Serial Adapter could appear to succeed while nothing actually changed. The RS Serial Adapter now sends the aux on/off command in the byte order the controller expects; an adapter the master is not polling — or a controller still starting up or in a fault state — no longer silently swallows the command, but instead routes to a controller that can act (or reports an honest failure). The web UI no longer shows a premature "Applied": a command stays pending until the controller confirms the new state, or it times out.

## [0.3.0-beta.2] - 2026-06-17

### Changed

- **Prerelease Docker images are tagged `edge`.** Stable releases continue to move the `latest` tag on GHCR; prereleases now move a rolling `edge` tag (in addition to the exact `<version>` tag), so you can track the newest prerelease with `ghcr.io/<owner>/aqualink-automate:edge`.

### Fixed

- **Trends chart renders when the page opens.** The Trends graph could appear blank when the app opened directly on that view, because the chart tried to draw before its panel had been laid out. It now draws as soon as the panel has a size, and redraws on window resize.
- **Trends selections survive a reload.** The chosen metrics, time range, and the show-inactive toggle are remembered across page reloads.

## [0.3.0-beta.1] - 2026-06-17

### Added

- **Show the aux id alongside the friendly name.** A new `show_aux_id_in_label` preference (off by default) renders device names as `Pool Light (Aux5)` in the web UI. The canonical label used for command dispatch, MQTT, and Home Assistant is unchanged.

### Changed

- **Trends page redesign.** The Trends view is rebuilt around faceted, vertically-stacked panels that share one time axis and a synchronized hover crosshair — a temperature axis, an auto-scaled water-chemistry overlay, and an equipment-runtime timeline (on/off bars reconstructed from transitions) — with per-window stats (now / min / max / avg) and grouped metric pickers. Device history is keyed by the equipment's stable UUID and carries its friendly label, so a device renamed after discovery (e.g. `Aux5` → `Pool Light`) is a single series rather than two; legacy duplicate series are folded in automatically.
- **Stable auxiliary identities.** Auxiliaries are assigned a deterministic identity derived from their hardware aux id instead of a random one regenerated each run, so a device keeps the same identity across restarts and reinstalls. Aux-id labels are also parsed consistently — `Aux5`, `Aux 5`, and a friendly name like `Pool Light` all resolve to the same device for control.

### Fixed

- **Auxiliaries no longer duplicate after a restart.** Equipment restored from the cache at start-up is reconciled with live discovery by stable identity, so devices such as multiple `Swim Jet` / `Spa Jet` outputs are no longer doubled-up on the dashboard after an upgrade or restart.

## [0.2.0-beta.4] - 2026-06-17

### Added

- **Jandy/Zodiac RS-485 integration.** Decode and control AquaLink RS panels over the RS-485 serial protocol.
- **Pentair RS-485 support.** Pentair equipment is decoded alongside Jandy/Zodiac: VSP/IntelliFlo pumps, IntelliChlor salt-water generators, and IntelliCenter/EasyTouch controllers. The protocol is auto-detected from the frame preamble, so a mixed or Pentair-only bus needs no extra configuration.
- **Spa-side remote support.** Dual Spa Switch and Spa Link spa-side remotes are decoded, emulated, and surfaced in the web UI (button presses and LED state).
- **Chlorinator / AquaRite support.** AquaPure and AquaRite salt-water generators report salt PPM, output percentage, and status, including boost mode.
- **Serial connectivity options.** Connect over a physical USB-to-RS485 adapter, or over the network to a remote serial server using RFC2217 or a raw TCP stream.
- **Record and replay.** Capture live serial traffic to a `.cap` file with `--record-serial`, then replay it offline. Recording can also be started and stopped at runtime from the diagnostics view.
- **Matter (smart-home) bridge.** Expose the pool equipment to Apple Home, Google Home, Amazon Alexa, and Samsung SmartThings over Matter. The bridge runs as a Node.js sidecar and is **on by default**; opt out with `--matter false` (config-file key `matter = false`). See [docs/MATTER.md](docs/MATTER.md).
- **MQTT integration with Home Assistant auto-discovery.** Publish system, pool, and per-body state to an MQTT broker, and have entities appear in Home Assistant automatically via the MQTT discovery payload. Command topics route back to the equipment.
- **Web UI.** An Alpine.js single-page app for monitoring and controlling equipment, served by the built-in HTTP server.
- **HTTP REST API and WebSocket protocol.** Read and control equipment over HTTP routes (under `/api/...`) and stream live updates over WebSocket. The OpenAPI spec is served at `GET /api/swagger.yaml`.
- **Health check endpoints.** `GET /api/health` is an unauthenticated **liveness** probe returning `{"status":"ok","uptime_seconds":N}`. The Docker image ships a `HEALTHCHECK` that polls it, so orchestrators (Docker, Kubernetes) can detect and restart a wedged container. It stays reachable without credentials even when `--api-auth-token` is set, and carries no sensitive data. A richer `GET /api/health/detailed` adds a **readiness** view — overall readiness (`200` when configured, `503` while starting), uptime, version, and per-subsystem checks (configuration + equipment validation, equipment count, MQTT connectivity); it is gated by the bearer-token policy since it exposes internal state.
- **Prometheus metrics.** Scrape runtime metrics from `/metrics` in the Prometheus text exposition format.
- **History database.** Enable a time-series store with `--history-db` and query it via `GET /api/history/series` (list series, or fetch bucket-averaged points for one series). The Trends page charts this history.
- **Scheduler.** Run time-based automation from a schedules file with `--schedules-file`, managed over a CRUD API: `GET`/`POST /api/schedules` (POST creates a schedule, returning `201` plus the new entity) and `GET/PUT/DELETE /api/schedules/{uuid}`.
- **Preferences and equipment cache.** Persist user preferences with `--preferences-file` (exposed at `/api/preferences`) and cache discovered equipment with `--equipment-cache-file`. When the respective file option is empty, the feature stays in memory only or disabled.
- **Alerting.** Raise alerts on low salt and serial communications loss, and POST every alert transition to a webhook with `--alert-webhook-url`.
- **Configurable container user (`PUID`/`PGID`).** The Docker image runs the app as a configurable uid:gid instead of a hard-coded `10000`. Set `PUID`/`PGID` (defaults `10000`); the entrypoint starts as root, remaps its user, chowns `/data`, then drops privileges to that user via `gosu`. `PUID=0` keeps it running as root. Bind-mounted read-only config still needs to be readable by the chosen uid on the host.

### Changed

- **API access control is opt-in.** The HTTP/WebSocket control plane can require a bearer token, restrict origins to an allow-list, and demand a CSRF header on state-changing requests. All of these are **off by default**, preserving the historical no-auth behavior unless you enable them (for example, by passing `--api-auth-token`).

### Security

- **The server binds to localhost by default and authentication is off.** With auth disabled, anyone who can reach the bound address can read and control your pool equipment. Enable `--api-auth-token` and bind only to trusted networks before exposing the server beyond localhost.
- **MQTT credentials are sent in cleartext without TLS.** Use TLS for any broker that is not on a fully trusted local network, and never use `--mqtt-tls-skip-verify` in production.
