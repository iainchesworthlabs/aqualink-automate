## What's Changed since v0.18.0-rc.9

This release candidate corrects the Diagnostics page on slow devices, shows more equipment there, and makes the Arzopa wall panel start faster. If you update from an earlier version, also read the notes of [0.18.0-rc.9](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.9), [0.18.0-rc.8](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.8), [0.18.0-rc.7](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.7), [0.18.0-rc.6](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.6), [0.18.0-rc.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.5), [0.18.0-rc.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.4) and [0.18.0-rc.2](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.2).

### Changed

- **The warning about a slow message shows if the app or the computer caused the delay.** It now shows the processor time and the type of the message. Little processor time means that the computer did not run the app at that moment, for example because of other programs. Windows does not show the processor time.

- **The setup page of the Arzopa wall panel hides the Wi-Fi password.** It shows each new character for a moment, and a button shows or hides the complete password. The page for the Tracy profiler gives a clear warning that the panel starts again immediately, and the texts about Wi-Fi are shorter.

- **The Arzopa wall panel starts faster.** It does not wait for the network adapter and for a fixed time before it starts the dashboard. Also, the measurements for the Tracy profiler use much less processor time.

### Fixed

- **The Diagnostics page no longer blocks a slow device, such as the Arzopa wall panel.** The server sent all the statistics for each message on the bus, about 40 times a second, and the page drew its figures and its graph again each time. Now a client gets them at most once in a second. Before, such a device could stay on Diagnostics after a touch on the menu.

- **Diagnostics shows all devices on the bus, with the correct names.** The list of actual devices now includes equipment such as a chlorinator, a heater, a pump, a ChemLink or a light, with the values that the app decodes. The AqualinkTouch that the app emulates and an iAqualink had the same name, `IAQ`. Now each card has its own name.

- **The log shows the MQTT and Matter settings only when the app starts.** Before, the same lines also came each time a web page read the settings, which looked like a second start.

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

The panel tests in this table were done with 0.18.0-rc.9 and earlier versions.

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.10`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.10/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.10` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.10` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.10.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.10/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.10.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.10/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.10/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.9...v0.18.0-rc.10

> **Release candidate.** Please report all problems.
