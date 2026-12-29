## What's Changed since v0.18.0-rc.2

This is a release candidate. If you update from an earlier version, also read the notes of [0.18.0-rc.2](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.2), [0.18.0-rc.1](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-rc.1), [0.18.0-beta.5](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.5), [0.18.0-beta.4](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.4) and [0.18.0-beta.3](https://github.com/iainchesworthlabs/aqualink-automate/releases/tag/v0.18.0-beta.3).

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
| Quick Controls (before: the simple screen): start the spa, and turn off | The same as at the OneTouch |
| Heater cooldown | Shown while the panel kept the pump on |
| Start-up reading with a name on each auxiliary | Complete, with the programs |
| Service mode, Timeout mode and Auto | Shown correctly |

**New in this version:** the choice of MQTT or Matter, direct access, the approval of wall panels, and the setup of the photo frame panel from Settings.
**New since 0.18.0-rc.2:** the card on the Settings page that selects the features of the panel, and the question to the panel if service mode or timeout mode is still on.
**On by default since 0.18.0-rc.2:** the faster commands, the change notices, the correction of the panel clock and the changes of the Spa Link buttons, if your panel has the necessary revision. To turn them off, set `jandy_faster_commands`, `jandy_panel_clock` and `jandy_spa_link_buttons` to `off`.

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

## Home Assistant

**Already have the add-on installed?** This release updates the **Edge** channel (`Aqualink Automate (Edge)`) to `0.18.0-rc.3`. The **stable** channel stays on `0.14.0-beta.1`. **New install:** add `https://github.com/iainchesworthlabs/aqualink-automate#main` as a repository in **Settings → Add-ons → ⋮ → Repositories**, then install. See [docs/homeassistant-addon.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.3/docs/homeassistant-addon.md).

## Artifacts

Each file has a SHA-512 checksum, a GPG signature, and attestations for the build provenance and the SBOM:

| Platform | Files |
|---|---|
| Linux (arm64, Raspberry Pi) | `…_arm64.deb` · `…aarch64.rpm` · `…-Linux-arm64.tar.gz` |
| Linux (amd64) | `…_amd64.deb` · `…x86_64.rpm` · `…-Linux-amd64.tar.gz` |
| Windows | `.exe` (NSIS) · `.zip` |
| macOS | `.dmg` · `.tar.gz` |
| Docker | `ghcr.io/iainchesworthlabs/aqualink-automate:0.18.0-rc.3` (`linux/amd64` and `linux/arm64`); the `edge` tag also changes |
| Home Assistant add-on | `ghcr.io/iainchesworthlabs/aqualink-automate/homeassistant-{arch}:0.18.0-rc.3` |
| Home Assistant companion package | `aqualink-automate-homeassistant-companion-0.18.0-rc.3.zip`, see [docs/homeassistant-companion.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.3/docs/homeassistant-companion.md) |
| Photo frame wall panel (Arzopa P156W) | `aqualink-automate-panel-p156w-0.18.0-rc.3.img.xz` (SD card image) and `.upd` (upgrade), see [docs/photo-frame-panel.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.3/docs/photo-frame-panel.md) |
| Provenance | `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`; `SHA512SUMS`(`.asc`) and one `.asc` for each file |

Full install instructions: [docs/INSTALL.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/v0.18.0-rc.3/docs/INSTALL.md).

**Full Changelog**: https://github.com/iainchesworthlabs/aqualink-automate/compare/v0.18.0-rc.2...v0.18.0-rc.3

> **Release candidate.** Please report all problems.

