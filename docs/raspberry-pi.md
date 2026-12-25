# Running on a Raspberry Pi

You can operate Aqualink Automate on a Raspberry Pi that is near your pool equipment and
connected to the AquaLink RS-485 bus. This page gives the procedure for a Pi. For all
options, see [configuration.md](configuration.md). For other hosts, see
[hardware-server-automation.md](hardware-server-automation.md).

## Which Pi

| Model | Notes |
|-------|-------|
| **Pi 5 / Pi 4** | More than sufficient. You can also use the Docker image with the Matter bridge. |
| **Pi 3 / Zero 2 W** | Sufficient for the app and the web UI. The Zero 2 W (512 MB RAM) has the lowest cost. |

Use the **64-bit (arm64) Raspberry Pi OS** (Bookworm or newer). The `.deb`, `.rpm` and
`.tgz` packages are for `arm64` and `amd64`. The app does not support the 32-bit
Raspberry Pi OS.

## Install

1. Download the `arm64` `.deb` file from the
   [latest release](https://github.com/iainchesworthlabs/aqualink-automate/releases).
2. Install it. The package includes its runtime libraries, so a standard Raspberry Pi OS
   needs no other packages.

```bash
sudo apt install ./aqualink-automate_*_arm64.deb
```

This command installs:

- the app
- a `systemd` service
- the `aqualink` service account, which is in the `dialout` group for serial access
- a default configuration file at `/etc/aqualink-automate/aqualink-automate.conf`.

The service is **enabled at boot, but it is not started yet**. You must set your serial
port first (see below).

## Connect the RS-485 bus

You must have an RS-485 transceiver between the Pi and the AquaLink bus. There are two
usual methods.

### A. USB-RS485 adapter (easiest)

Connect a USB-RS485 adapter (FTDI, CH340, or CP2102). It shows as `/dev/ttyUSB0`:

```bash
ls -l /dev/serial/by-id/      # make sure that the Pi detects the adapter
```

The number in `/dev/ttyUSB0` can change after a restart, or when you connect the adapter
again. To get a name that does not change, copy the udev template and remove the comment
mark from the line for your adapter:

```bash
sudo cp /usr/share/doc/aqualink-automate/examples/60-aqualink-automate.rules.example \
        /etc/udev/rules.d/60-aqualink-automate.rules
sudoedit /etc/udev/rules.d/60-aqualink-automate.rules     # uncomment your adapter
sudo udevadm control --reload-rules && sudo udevadm trigger
ls -l /dev/aqualink-rs485                                 # -> your adapter
```

### B. GPIO UART + RS-485 HAT (no USB port used)

If you use a MAX485 or transceiver HAT on the 40-pin header, enable the **PL011** UART.
Also disable the login console on that port:

```bash
sudo raspi-config        # Interface Options -> Serial Port:
                         #   login shell over serial?  NO
                         #   serial hardware enabled?  YES
```

The PL011 on `/dev/ttyAMA0` is better than the mini-UART. To use it, add these lines to
`/boot/firmware/config.txt`:

```
enable_uart=1
dtoverlay=disable-bt        # makes PL011 (/dev/ttyAMA0) available on Pi 3/4/Zero 2 W
```

Restart the Pi. Then use `serial-port = /dev/ttyAMA0`.

## Configure and start

Set your serial device in the configuration file. Then start the service:

```bash
sudoedit /etc/aqualink-automate/aqualink-automate.conf
#   serial-port = /dev/aqualink-rs485      (or /dev/ttyUSB0, or /dev/ttyAMA0)

sudo systemctl start aqualink-automate
sudo systemctl status aqualink-automate
journalctl -u aqualink-automate -f         # show the log as it changes
```

The web UI is at `http://<pi-address>:9000`. To use port 80, set `http-port = 80` in the
configuration file. The service has `CAP_NET_BIND_SERVICE`, so it does not need root
access for this port.

**Security:** If the UI is available on your LAN, enable authentication. See
[SECURITY.md](SECURITY.md).

## Updating / uninstalling

```bash
sudo apt install ./aqualink-automate_<newer>_arm64.deb   # update (keeps the configuration)
sudo systemctl status aqualink-automate                   # an update restarts the service

sudo apt remove aqualink-automate                         # remove (keeps the /etc configuration)
sudo apt purge  aqualink-automate                         # also remove the configuration and state
```

## Troubleshooting

- **`status` shows that the serial port cannot open.** Do these checks:
  1. Make sure that the device path is correct.
  2. Make sure that the adapter is connected.
  3. Make sure that the `aqualink` user is in the `dialout` group (`id aqualink`).
  4. If you added a udev rule, run `udevadm trigger` again.
- **You cannot open the UI from a different machine.** The default configuration binds to
  `0.0.0.0`. Make sure that the firewall of the Pi permits the connection. Also make sure
  that you use the LAN address of the Pi and the correct port (`9000` by default).
- **You need the log.** All log records go to the journal:
  `journalctl -u aqualink-automate -e`.
