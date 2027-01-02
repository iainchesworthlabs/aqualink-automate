# Linux wall panel

*For developers who work on the system that makes an Arzopa P156W photo frame a wall panel.*

The panel starts Linux from an SD card and shows the web interface of Aqualink Automate on the full screen. The Android of the frame stays on its internal storage. Without the card, the frame starts Android.

For the instructions for users, see [Arzopa wall panel](../docs/photo-frame-panel.md).

The first start, upgrades over the network, and a complete card image from the release job were tested on a real frame.

## Supported hardware

Only the board `rockchip,rk3326-rf102g-lp3-v10` (Arzopa P156W, 15.6 inch, touch). Frames that look the same can have a different board with other voltages. Do not use this system on them.

## Parts

| Folder | Contents |
|---|---|
| `boot/` | The boot loader: U-Boot and TF-A for this board, and `build.sh` |
| `kernel/` | Linux 7.1.2: configuration, device tree, patches, and `build.sh` |
| `initramfs/` | The first program. It selects the system on the card and starts it |
| `system/` | The Debian packages, and the programs in `/opt/panel` |
| `image/` | `make-card.py`, which makes the SD card image, `make-update.py`, which makes a signed upgrade, and `make-start-picture.py`, which draws the picture for the start |
| `keys/` | The public keys for upgrades, and how to make them |
| `tests/` | Tests that need no panel |

The patches in `kernel/patches/frame156/` come from [nerves_system_rk3326_frame156](https://github.com/bbangert/nerves_system_rk3326_frame156) (GPL-2.0). They are for a similar frame and we did not change them. The patches one level up are ours. All patches and the device tree have the licence of the Linux kernel, not the licence of this repository.

## Build

Use Debian or Ubuntu, as root. The scripts name the necessary packages.

```bash
openssl genpkey -algorithm ed25519 -out panel-key.pem
openssl pkey -in panel-key.pem -pubout -out panel-key.pub
panel/build.sh /var/tmp/panel /var/tmp/panel-output 0.18.0 panel-key.pub test
python3 -I panel/image/make-update.py panel-key.pem upgrade.upd system=/var/tmp/panel-output/system.squashfs
```

The output folder also has `card.img`, the complete SD card.

The last argument of `build.sh`, `test`, makes a test system. It runs signed scripts from the network, and shows its logs on port 8080. Do not release it. Do not put a private key into the repository.

### Profile the panel with Tracy

Each system contains the Tracy client, which `tracy/build.sh` compiles. The setting **Tracy profiler** on the setup page turns it on and off, and the panel starts again after a change. It is off in a release and on in a test system until somebody selects a value. When it is off, the programs do not load the client, so there is no open port and no cost.

Connect Tracy 0.15.1 to port 8086 for the browser and the page, and to port 8087 for the settings service. It records only while the profiler is connected. To record a start, start the connection while the panel starts.

The trace shows the touches, the pictures, the page loads, the requests, and the programs that the settings service starts. Plots show the processor time and the memory of each program, the graphics chip, and the temperature. The kernel of the panel has no function trace, so Tracy cannot show the threads of WebKit or the switches between threads. The zone `read the load` shows the cost of the plots.

The protocol of Tracy has no password. The client cannot send files (`TRACY_NO_CODE_TRANSFER`), but a changed profiler can read the memory of the programs, which contains the Wi-Fi password. Thus the setup page gives a warning.

A build does not take newer Debian packages if the work folder has packages already. Delete `root` in the work folder to get them.

## Start from the card

1. The first loader on the internal storage of the frame prepares the memory. It finds the mark in sector 64 of the card. `image/start_parts.py` always writes the value 1, "start from this card". The value 0 makes an update card, which can overwrite the internal storage.
2. The first loader reads TF-A from the partition `trust` and U-Boot from the partition `uboot`, and examines their checksums. Each partition has eight copies.
3. U-Boot reads the board name from the Android on the internal storage. If it is not the board in "Supported hardware", U-Boot does not start Linux. This U-Boot has no code that writes to a disk, and `boot/build.sh` examines this.
4. U-Boot starts Linux from the partition `boot`.
5. `initramfs/init` selects system a or b, and starts the kernel of that system through kexec.

The logo shows from step 4 until the first page is there: `initramfs/show-picture.c` draws it, and then `system/kiosk.py`. The picture has the version only after step 5.

An upgrade replaces only a system. It does not change the boot loader or the partition `boot`, so an old card shows the start picture only after step 5.

## Upgrade

The card holds two systems. `system/upgrade.py` looks for a new version on GitHub, and installs it when a person selects that on the setup page. It gives the file to `system/update.py`, which also accepts a signed upgrade from the network on port 8081. A browser gets a page there to select a file. `system/reporting.py` tells Aqualink Automate the version of the panel two times a minute (`POST /api/wall-panels/report`). When an administrator asks for an upgrade there, the answer has the version, and `upgrade.py` installs it if it is newer:

```bash
curl -T upgrade.upd http://<panel>:8081/
```

The upgrade goes to the system that is not in use, and the panel starts it as a trial. The panel keeps it after the dashboard was visible for about 75 seconds with a network connection. After two starts without success, the old system comes back.

- The signature covers the checksum, the version and the board (`make-update.py version=… board=…`). The panel refuses a file for a different board, and a file with a version that is not the selected one.
- `system/slots.py` writes the first bytes of a system last, after it examined the rest. So a system that is not complete cannot start.
- `initramfs/init` of the running system counts the starts in `starts.txt` on the log partition, and `system/start` removes this file when a page was visible for about 45 seconds. After three starts without success, the other system starts. This does not need a network.
- "Go back" on the setup page starts the other system as a trial, in the same way as an upgrade.
- An upgrade never changes the boot loader and the first kernel (partitions `uboot`, `trust` and `boot`), because there is only one of each. To change them, write the card again.

## Touch firmware

The touch chip loses its firmware when the power goes off, so the driver sends it at each start. The firmware belongs to the maker of the frame and has no licence, so it is not in this repository or in an image.

At the first start, `initramfs/touch-firmware.c` reads it from the Android kernel on the internal storage of the frame, and `initramfs/init` keeps it on the SD card. The panel never writes to the internal storage:

- The device tree gives the storage the property `never-write`. Patch 0006 then refuses each command that is not on a list of read commands.
- Linux also sees the storage as read-only, and `init` does not read it if it is not.
- `init` removes the storage from the system before the dashboard starts.

## Settings

At the first start, `system/panel.html` shows a guide: language, network, time zone, address, and first screen. The panel saves `ready` in the settings after the last step.

To open the setup page, touch **Panel setup** on Quick Controls, select **Settings > Open panel setup** in the web interface, or hold the top left corner of the screen for 2 seconds. `kiosk.py` measures the hold and shows its bar above the page, so it operates also when the page is stuck. The page has the network, the address of Aqualink Automate, the time zone, the language, the brightness, and the locked position of the picture. The position is horizontal unless you change it. The settings stay on the SD card.

`system/connection.py` asks the address for `/api/health` in the background and gives the reason for each failure: name, port, no answer, or certificate. The panel uses the certificate authorities of Debian. The panel never skips the check of a certificate. If the server sends `http` to `https` on the same host, the panel saves the new address.

`system/authority.py` lets a person accept the authority of a home network. If the only problem is an unknown authority, the setup page shows the last certificate that the server sent, with its SHA-256 fingerprint. The person compares it with a different computer. `panel.py` then keeps that one certificate in the settings, only for that address, and adds it to the authorities of Debian for its own check and for the browser. The browser reads this list only when it starts, so it starts again. The signature, the dates, and the name in the certificate must still be correct.

If the server requires a login, a person approves the panel once. The page then has a key in `localStorage`, under `aqualink_panel_key`. The browser keeps its data in memory only, so the panel keeps the key with the settings:

- When the key changes, the page calls `webkit.messageHandlers.panel.postMessage({pairing: key})`, or sends `null` when it has no key any more.
- `kiosk.py` puts the key into `localStorage` before the scripts of the page start, only at the address that it belongs to.
- `panel.py` accepts a key only for the address in the settings. If the address changes to a different server, it deletes the key.

Someone who has the card can read the key. Remove the approval in Aqualink Automate if you lose the card.

### Languages

The setup page has the same languages as the web interface. The texts are in `system/languages/<code>.json`, and English is the reserve. `panel.py` and `connection.py` send the key of a text and its values, and the page makes the sentence.

The panel has one language for the setup page and the web interface:

- `panel.py` keeps it in the settings, as `language`.
- `kiosk.py` sets `window.panelLanguage` and `localStorage.locale` before the scripts of each page start (`system/language.py`).
- If a person selects a language in the web interface, `assets/web/scripts/i18n.js` sends `{language: code}` to the panel, and not to the server. The language that the server keeps for other devices does not change, and does not replace the one of the panel.
- A panel from before this step has no language in its settings. The setup page is then in English, and the web interface finds its language in the usual way.

`fonts-vlgothic` and `fonts-wqy-microhei` have the characters for Japanese and Chinese. To add a language, add its file, and add it to `LANGUAGES` in `panel.html`. `tests/test_language.py` compares the keys, the values, and the list with the web interface.

### Light and dark mode

The setup page has the colours that the web interface uses. `kiosk.py` reads the attribute `data-theme` of each page (`system/theme.py`), and `panel.py` keeps the value in the settings, as `theme`. At the next start, the web interface gets it, if the browser has no other value. A preference that the server keeps for a person has priority. `tests/test_theme.py` makes sure that each colour of `panel.html` has a light and a dark value.

## Tests

```bash
python3 -m pytest panel/tests
```
