> [!WARNING]
> **If you have a real iAqualink, turn off the faster commands in this version.**
>
> On a panel with REV T or later, this version turns on the faster commands automatically. The panel can then send the status of the pool to the app, and not to the iAqualink. The iAqualink app can show the system as offline.
>
> - Home Assistant add-on: set `jandy_faster_commands` to `off`, then restart the add-on.
> - All other installations: start the app with `--jandy-fast-touch-panel off`, or put `jandy-fast-touch-panel=off` in the configuration file. If you set `--jandy-one-message-setpoints`, `--jandy-one-message-switching` or `--jandy-change-notices` to `on`, remove these options also.
> - If the iAqualink stays offline, restart it.
>
> The commands of the app continue to work, but some of them are slower. [0.18.0-rc.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.4) has the correction. After you update, you can set the option to `auto` again.

> [!WARNING]
> **A slow network serial link can still operate the wrong equipment.**
>
> With RFC 2217 or raw TCP, the panel can take a late reply of the app as a button. The app prevents some late replies, but it cannot prevent all of them.
>
> - If you use a network serial link, turn on `listen_only` in the Home Assistant add-on, or use `--jandy-disable-emulation`, before you start this version. The app then shows the pool status and sends nothing to the panel.
> - Look for the alert "Commands paused" for some time. Allow control only if you are at the panel and can see the equipment.
> - If a computer carries the serial link, do not run heavy tasks on it. A USB adapter on the computer that runs the app is safer.

## What's Changed since v0.18.0-rc.1

This is a release candidate. If you update from an earlier version, also read the notes of [0.18.0-rc.1](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.1), [0.18.0-beta.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.5), [0.18.0-beta.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.4) and [0.18.0-beta.3](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.3).

### What passed on a real panel

We tested the app on a Jandy AquaLink RS-8 Combo panel (REV T), through an RFC 2217 serial link.

| Function | Result |
|---|---|
| On and off from the app and from Home Assistant, for the pool light and the seven auxiliaries | The panel confirmed each command |
| Pool and spa set points, through the Serial Adapter and in one message | The panel confirmed each change |
| Chlorinator level, through the OneTouch menus and through the fast touch panel | The panel confirmed each change, also with the filter pump off |
| Programs of the controller | Read, created, changed and deleted from the app |
| Spa Link buttons | A button was changed and changed back |
| Change notices from the panel, beside a real iAqualink | The app showed each change that the panel reported |
| On/off command in one message, with the pool light | The panel confirmed it |
| Quick restart of the app | The model of the panel was read, and the faster commands were available |
| Selection of the features by the panel revision | All features of REV T came on at the start, and went off with the setting `off` |
| Correction of the panel clock | A difference of 4 minutes was corrected |
| Schedules of the app | Started and stopped at the local time |
| Simple screen: start the spa, and turn off | The same as at the OneTouch |
| Heater cooldown | Shown while the panel kept the pump on |
| Start-up reading with a name on each auxiliary | Complete, with the programs |
| Service mode, Timeout mode and Auto | Shown correctly |

**New:** the card on the Settings page that selects the features of the panel, and the question to the panel if service mode or timeout mode is still on.
**On by default now:** the faster commands, the change notices, the correction of the panel clock and the changes of the Spa Link buttons, if your panel has the necessary revision. To turn them off, set `jandy_faster_commands`, `jandy_panel_clock` and `jandy_spa_link_buttons` to `off`.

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

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.2`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.2/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.2` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.2` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.2.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.2/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.2.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.2/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.2/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.1...v0.18.0-rc.2

> **Release candidate.** Please report all problems.
