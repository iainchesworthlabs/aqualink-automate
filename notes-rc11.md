## What's Changed since v0.18.0-rc.10

With this release candidate you can upgrade an Arzopa wall panel from the app or on the panel itself, and the panel ignores false touches. It also has an alert for a heater fault, and corrects the filtration run, the Matter bridge, and the replies to the panel on a busy computer. If you update from an earlier version, also read the notes of [0.18.0-rc.10](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.10), [0.18.0-rc.9](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.9), [0.18.0-rc.8](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.8), [0.18.0-rc.7](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.7), [0.18.0-rc.6](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.6), [0.18.0-rc.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.5), [0.18.0-rc.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.4) and [0.18.0-rc.2](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.2).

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
| Chlorinator level through the fast touch panel, beside a real iAqualink | The panel confirmed 60%, 55% and 60%, and the iAqualink stayed online for the 15 minutes of the test |
| Filtration run: the panel stopped the filter pump early, after a heater cooldown | The app started the pump again after about one minute, and the pump stopped at the end of its program |

The panel tests in this table were done with 0.18.0-rc.10 and earlier versions.

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.11`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.11/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.11` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.11` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.11.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.11/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.11.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.11/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.11/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.10...v0.18.0-rc.11

> **Release candidate.** Please report all problems.
