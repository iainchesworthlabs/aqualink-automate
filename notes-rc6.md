## What's Changed since v0.18.0-rc.5

This is a release candidate. If you update from an earlier version, also read the notes of [0.18.0-rc.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.5), [0.18.0-rc.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.4) and [0.18.0-rc.2](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.2).

**If you have a real iAqualink:** on a panel with REV T or later, the setting `auto` of `jandy_faster_commands` now adds one more AqualinkTouch panel beside it. The one-message commands and the change notices stay off, because they can put the iAqualink offline. If your iAqualink phone app shows the pool as offline after this update, set `jandy_faster_commands` to `off`, and tell us.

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

The panel tests in this table were done with 0.18.0-rc.5 and earlier versions.

**New in this version, and off by default:** filtration runs. To use one, edit the program of the filter pump on the Schedules page.

### Added

- **Filtration runs: the filter pump operates for the full time of its program.** The panel can stop the pump early, for example when the water has its set temperature. If you select "Sanitisation filtration run" for a filter pump program on the Schedules page, the app switches the pump on again. It does not do this if you switch the pump off, and not in Service mode. This is new and off by default.

- **The Schedules page tells you when a pool heater program overlaps the program of the filter pump.** The panel can then stop the pump before its off time. If the app scheduler is on, the note also tells you how to get the full filtration time.

- **Arzopa wall panel: the setup of the panel is in all nine languages, and "Select your language" is its first step.** Before, it was in English only. The dashboard and Quick Controls on the panel use the same language. You can change it later on the setup page, or in Settings on the panel. The change is for that panel only.

### Changed

- **The app changes the chlorinator output faster beside a real iAqualink.** On a panel with REV T or later, the app now adds its AqualinkTouch also if there is a real iAqualink on the bus. The real iAqualink keeps its status pages. The one-message commands and the change notices stay off beside a real iAqualink, because they can put it offline. To turn the AqualinkTouch off, set `jandy-fast-touch-panel` to `off`. In the Home Assistant add-on, set `jandy_faster_commands` to `off`.

### Fixed

- **After a change of the chlorinator output through the AqualinkTouch pages, the panel is no longer slow for some seconds.** The app opened the menu of the panel six times to go back to the home page, and the panel stops all displays for 1.5 seconds at each page. The app now goes to the home page directly.

- **The chlorinator output on the screen no longer changes between the old and the new value after a command.** The panel can report the old value for some seconds. The app now shows the new value during this time. If the panel still reports a different value 30 seconds after the command, the app reads it again and shows it.

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.6`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.6/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.6` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.6` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.6.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.6/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.6.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.6/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.6/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.5...v0.18.0-rc.6

> **Release candidate.** Please report all problems.
