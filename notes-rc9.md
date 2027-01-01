## What's Changed since v0.18.0-rc.8

This release candidate makes the app use less CPU, gives the wall panel a better setup page, and adds tools to find the cause of a slow app. If you update from an earlier version, also read the notes of [0.18.0-rc.8](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.8), [0.18.0-rc.7](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.7), [0.18.0-rc.6](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.6), [0.18.0-rc.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.5), [0.18.0-rc.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.4) and [0.18.0-rc.2](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.2).

**Home Assistant can show a message about the statistics of "Freeze Protect Temperature".** This entity is now a setting and has no long-term statistics. You can delete the old statistics.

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

The panel tests in this table were done with 0.18.0-rc.8 and earlier versions.

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.9`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.9/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.9` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.9` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.9.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.9/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.9.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.9/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.9/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.8...v0.18.0-rc.9

> **Release candidate.** Please report all problems.
