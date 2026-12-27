> [!WARNING]
> **A slow network serial link can still operate the wrong equipment.**
>
> With RFC 2217 or raw TCP, the panel can take a late reply of the app as a button. The app prevents some late replies, but it cannot prevent all of them.
>
> - If you use a network serial link, turn on `listen_only` in the Home Assistant add-on, or use `--jandy-disable-emulation`, before you start this version. The app then shows the pool status and sends nothing to the panel.
> - Look for the alert "Commands paused" for some time. Allow control only if you are at the panel and can see the equipment.
> - If a computer carries the serial link, do not run heavy tasks on it. A USB adapter on the computer that runs the app is safer.

## What's Changed since v0.18.0-beta.5

This is a release candidate. If you update from an earlier version, also read the notes of [0.18.0-beta.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.5), [0.18.0-beta.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.4) and [0.18.0-beta.3](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.3).

### What passed on a real panel

We tested the app on a Jandy AquaLink RS-8 Combo panel (REV T), through an RFC 2217 serial link.

| Function | Result |
|---|---|
| On and off from the app and from Home Assistant, for the pool light and the seven auxiliaries | The panel confirmed each command |
| Pool and spa set points, through the Serial Adapter and in one message | The panel confirmed each change |
| Chlorinator level, through the OneTouch menus and with `jandy_fast_commands: pages` | The panel confirmed each change, also with the filter pump off |
| Programs of the controller | Read, created, changed and deleted from the app |
| Spa Link buttons (`jandy_spa_link_editing`) | A button was changed and changed back |
| Change notices from the panel, beside a real iAqualink (`jandy_fast_commands: pages_and_notices`) | The app showed each change that the panel reported |
| On/off command in one message, with the pool light (`jandy_fast_commands: all`) | The panel confirmed it |
| Quick restart of the app | The model of the panel was read, and the faster commands were available |
| Correction of the panel clock (`jandy_correct_panel_clock`) | A difference of 4 minutes was corrected |
| Schedules of the app | Started and stopped at the local time |
| Simple screen: start the spa, and turn off | The same as at the OneTouch |
| Heater cooldown | Shown while the panel kept the pump on |
| Start-up reading with a name on each auxiliary | Complete, with the programs |
| Service mode, Timeout mode and Auto | Shown correctly |

**New:** the panel activity (temperature check).
**Off by default:** `jandy_fast_commands`, `jandy_correct_panel_clock` and `jandy_spa_link_editing`. Turn on one at a time, and only when you can see the equipment. Do not use them on a slow network link.

### Photo frame wall panel

An SD card image makes an Arzopa P156W photo frame into a wall panel for the app. Write the card, put it into the frame, and answer the questions on the screen. The Android of the frame does not change. See the [guide](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.1/docs/photo-frame-panel.md).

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

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.1`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.1/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.1` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.1` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.1.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.1/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.1.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.1/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.1/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-beta.5...v0.18.0-rc.1

> **Release candidate.** Please report all problems.

