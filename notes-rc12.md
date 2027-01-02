## What's Changed since v0.18.0-rc.11

With this release candidate, Quick Controls explains a fault in plain words and tells a person what they can safely do. It also has an alert for a spa that does not become warmer, and a list of your kiosks and wall panels. If you update from an earlier version, also read the notes of [0.18.0-rc.11](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.11), [0.18.0-rc.10](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.10), [0.18.0-rc.9](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.9), [0.18.0-rc.8](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.8), [0.18.0-rc.7](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.7), [0.18.0-rc.6](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.6), [0.18.0-rc.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.5), [0.18.0-rc.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.4) and [0.18.0-rc.2](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.2).

### Added

- **Quick Controls tells a person without training what is wrong, and what they can safely do.** One bar shows the most important fault, such as water that does not move, a spa that is too hot, or no connection. Its button opens a screen with some steps, and then the person to call and the words to say. An administrator enters that person in **Settings > Quick Controls**. Normal behaviour that looks like a fault, such as the pump that runs after heating, gets the text "Nothing is wrong". The buttons are now off while the app does not hear the pool controller.

- **A new alert, `spa_not_warming`, tells you when the spa heater is on for 30 minutes and the water does not become warmer.** It also operates with a heater that the panel switches with a relay. The alert goes to Quick Controls, the alerts menu, the alert webhook, MQTT, Home Assistant, and the optional Pool Problem sensor in Matter.

- **You can find and manage each kiosk and wall panel in the app.** Settings and the Kiosk tab of Administration show each screen that connected, with its address, version, and last connection. You can rename, lock, unlock, or remove it. A locked screen shows the pool, and cannot control it. The log shows when a panel connects, goes away, or changes its address.

### Fixed

- **The web interface uses much less processor time while it shows an old temperature.** Before, it wrote "Last reading 25m ago" again each second, which kept a wall panel busy all day.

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

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.12`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.12/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.12` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.12` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.12.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.12/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.12.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.12/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.12/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.11...v0.18.0-rc.12

> **Release candidate.** Please report all problems.
