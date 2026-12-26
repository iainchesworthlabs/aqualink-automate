# Linux wall panel

*For developers who work on the system that makes an Arzopa P156W photo frame a wall panel.*

The panel starts Linux from an SD card and shows the web interface of Aqualink Automate on the full screen. The Android of the frame stays on its internal storage. Without the card, the frame starts Android.

**There is no release yet.** The start card still needs the boot loader of the frame, which we cannot publish. An open boot loader must replace it first.

## Supported hardware

Only the board `rockchip,rk3326-rf102g-lp3-v10` (Arzopa P156W, 15.6 inch, touch). Frames that look the same can have a different board with other voltages. Do not use this system on them.

## Parts

| Folder | Contents |
|---|---|
| `kernel/` | Linux 7.1.2: configuration, device tree, patches, and `build.sh` |
| `initramfs/` | The first program. It selects the system on the card and starts it |
| `system/` | The Debian packages, and the programs in `/opt/panel` |
| `image/` | `make-update.py`, which makes a signed upgrade |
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

The last argument of `build.sh`, `test`, makes a test system. It runs signed scripts from the network, and shows its logs on port 8080. Do not release it. Do not put a private key into the repository.

A build does not take newer Debian packages if the work folder has packages already. Delete `root` in the work folder to get them.

## Upgrade

The card holds two systems. The panel accepts a signed upgrade on port 8081:

```bash
curl -T upgrade.upd http://<panel>:8081/
```

The upgrade goes to the system that is not in use, and the panel starts it as a trial. The panel keeps it after the dashboard was visible for about 75 seconds with a network connection. After two starts without success, the old system comes back.

## Touch firmware

The touch chip loses its firmware when the power goes off, so the driver sends it at each start. The firmware belongs to the maker of the frame and has no licence, so it is not in this repository or in an image.

At the first start, `initramfs/touch-firmware.c` reads it from the Android kernel on the internal storage of the frame, and `initramfs/init` keeps it on the SD card. The panel never writes to the internal storage:

- The device tree gives the storage the property `never-write`. Patch 0006 then refuses each command that is not on a list of read commands.
- Linux also sees the storage as read-only, and `init` does not read it if it is not.
- `init` removes the storage from the system before the dashboard starts.

## Settings

Hold the top left corner of the screen for 3 seconds. The page has the network, the address of the pool app, the time zone, the brightness, and the locked position of the picture. The position is horizontal unless you change it. The settings stay on the SD card.

The page is not translated yet.

## Tests

```bash
python3 -m pytest panel/tests
```
