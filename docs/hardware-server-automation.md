# Server and hosting requirements

*For pool owners who select a machine for Aqualink Automate. This page is about the machine and its operating system. For the RS-485 wiring, see [RS-485 connectivity and wiring](hardware-rs485-connectivity.md). For the installation procedure, see [INSTALL.md](INSTALL.md).*

## Choosing a host

Aqualink Automate operates continuously. It reads the equipment status from the RS-485 bus, publishes data to MQTT and Home Assistant, and can supply a Matter bridge. The machine must have these properties:

- **It is always on.** If you set the machine to off at night, the app does not see changes, and automations that use its data stop.
- **It has a connection to the panel.** Use a USB-to-RS485 adapter on the machine, or a serial-over-ethernet adapter on the same network.
- **It has a small quantity of free CPU and memory.** The app is one native binary and does not need much. All the machines below are sufficient.

If you want Matter, also read [Deployment paths](#deployment-paths), because Matter has more requirements.

## Single-board computers

A single-board computer (SBC) has the lowest cost and uses little power. You can keep it near the pool equipment.

- **Raspberry Pi Zero 2 W (or equivalent).** This is sufficient for the app and the web UI.
- **Raspberry Pi 4/5 (or equivalent).** This has more CPU and memory. Select it if you want to use the Docker image with the Matter bridge, or other home services on the same board. It has a wired Ethernet port, which is the most reliable connection for Matter.

These boards use Linux, so they support the native binary and the Docker image. For the procedure, see the [Raspberry Pi guide](raspberry-pi.md).

## x86 mini-PC, NAS, or existing always-on server

If you already have a machine that is always on, you can use it.

- **x86 mini-PC.** A small mini-PC with Linux is faster than an SBC and has almost the same dimensions.
- **NAS.** You can use a NAS that supports Docker. Make sure that it can use a USB serial adapter, or that it can connect to a serial-over-ethernet adapter on the LAN.
- **Home server.** If you have a Linux server for other services (for example, Home Assistant), install Aqualink Automate there.

**Important:** For Matter with Docker, the machine must have **Linux**, and Docker must support the **host network**. Docker Desktop on macOS or Windows does not support this.

## Operating system and footprint

There are native binaries for Windows, Linux, and macOS:

| Platform | Package types | Best for |
|----------|---------------|----------|
| Linux | `.deb`, `.rpm`, `.tgz` | Servers and SBCs that are always on (recommended) |
| Windows | `.exe` (NSIS installer), `.zip` | Desktop use, or a [Windows service](configuration.md#running-as-a-windows-service) |
| macOS | `.dmg`, `.tgz` | Desktop use on a Mac |

For the downloads and the installation steps, see [INSTALL.md](INSTALL.md#pre-built-binaries).

We recommend Linux for a machine that is always on. The app operates there as a background service. Linux is also the only platform where you can pair the Matter bridge in Docker.

The Docker image uses `ubuntu:26.04`. The app in the image uses the `aqualink` user (uid/gid `10000`), which is not root. The image includes the Matter bridge, and its HTTP port is `80`.

## Deployment paths

There are two methods to operate Aqualink Automate. For the full procedures, see [INSTALL.md](INSTALL.md).

### Native binary

Install the package for your platform. This is the easiest method for a desktop or an SBC. The native packages do **not** include the Matter bridge. If you want Matter, use Docker on Linux.

By default, the server binds to **`127.0.0.1`**, so you can open the web UI only on the same machine. To open it from other machines on your LAN, bind to all interfaces:

```bash
# Make the web UI available on the LAN
aqualink-automate --address 0.0.0.0 --disable-https
```

**Security:** With `0.0.0.0`, all devices on your network can open the web UI, and authentication is off by default. Before you do this, enable authentication (see [SECURITY.md](SECURITY.md)).

You can also put the options in a configuration file. See the [Configuration reference](configuration.md#config-file-format-and-example).

### Docker

The Docker image includes the app and the Matter bridge. We recommend this method on a Linux machine if you want Matter. For the commands, see [Docker](INSTALL.md#docker) in the installation guide.

The app in the container binds to port `80`, and its user is not root. On some machines, this user cannot bind to a port below 1024. If this occurs, add the `CAP_NET_BIND_SERVICE` capability, or decrease `net.ipv4.ip_unprivileged_port_start`.

### Host networking for Matter

Matter uses **IPv6 mDNS (UDP `5540` and `5353`)** to find and pair devices. The bridge network of Docker does not send this traffic, so the container must use the **host network**. The [`docker-compose.yml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docker-compose.yml) file already has this setting.

**Important:** The host network is available **only on Linux**. On Docker Desktop (macOS or Windows), you cannot pair Matter from the LAN. There, set `MATTER_ENABLED=false` and use the usual `-p 80:80` port mapping. The app then operates without Matter.

For the pairing procedure, see [Matter integration](MATTER.md#networking-requirement-docker).

## See also

- [RS-485 connectivity and wiring](hardware-rs485-connectivity.md) — the connection between the machine and the pool panel.
- [INSTALL.md](INSTALL.md) — binaries, builds from source, and Docker.
- [Matter integration](MATTER.md) — the Matter bridge and its network requirement.
