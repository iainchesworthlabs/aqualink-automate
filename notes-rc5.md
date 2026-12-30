## What's Changed since v0.18.0-rc.4

This is a release candidate. If you update from an earlier version, also read the notes of [0.18.0-rc.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.4) and [0.18.0-rc.2](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.2).

**Look at your schedules if two auxiliaries have the same name.** A schedule now identifies its device by the id. A schedule for a name that is not unique does not run until you edit it and select the device. All other schedules continue without a change.

### What passed on a real panel

We tested the app on a Jandy AquaLink RS-8 Combo panel (REV T), through an RFC 2217 serial link.

| Function | Result |
|---|---|
| On and off from the app and from Home Assistant, for the pool light and the seven auxiliaries | The panel confirmed each command |
| Pool and spa set points, through the Serial Adapter and in one message | The panel confirmed each change |
| Chlorinator level, through the OneTouch menus and through the fast touch panel | The panel confirmed each change, also with the filter pump off |
| Programs of the controller | Read, created, changed and deleted from the app |
| Spa Link buttons | A button was changed and changed back |
| Change notices from the panel | The app showed each change that the panel reported |
| On/off command in one message, with the pool light | The panel confirmed it |
| Quick restart of the app | The model of the panel was read, and the faster commands were available |
| Selection of the features by the panel revision | All features of REV T came on at the start, and went off with the setting `off` |
| Correction of the panel clock | A difference of 4 minutes was corrected |
| Schedules of the app | Started and stopped at the local time |
| Quick Controls (before: the simple screen): start the spa, and turn off | The same as at the OneTouch |
| Heater cooldown | Shown while the panel kept the pump on |
| Start-up reading with a name on each auxiliary | Complete, with the programs |
| Service mode, Timeout mode and Auto | Shown correctly |
| Operation beside a real iAqualink | The iAqualink stayed online for the 15 minutes of the test, and its phone app showed the system as online |

The panel tests in this table were done with 0.18.0-rc.4 and earlier versions.

**New in this version, and off by default:** the commands for dimmers, light colours and laminar pulse controllers, and the changes of the ChemLink settings. We made them with the training emulators of the manufacturer. To turn them on, use the card **Panel features** on the Settings page.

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

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.5`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.5/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.5` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.5` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.5.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.5/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.5.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.5/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.5/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.4...v0.18.0-rc.5

> **Release candidate.** Please report all problems.
