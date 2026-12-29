# Aqualink Automate

Aqualink Automate gives you local control of Jandy/Zodiac (Fluidra) Aqualink RS pool controllers over RS-485. It has a web UI, an HTTP API, MQTT, and a Matter bridge. No cloud service is necessary.

<!-- Build & code health -->
[![CI](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/ci.yml/badge.svg)](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/ci.yml)
[![Code Scanning](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/automated-codescanning.yml/badge.svg)](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/automated-codescanning.yml)
[![Quality Gate Status](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&branch=develop&metric=alert_status)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate&branch=develop)
[![Coverage](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&branch=develop&metric=coverage)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate&branch=develop)
[![Security Rating](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&branch=develop&metric=security_rating)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate&branch=develop)
[![Maintainability Rating](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&branch=develop&metric=sqale_rating)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate&branch=develop)
<!-- Supply chain & project meta -->
[![OpenSSF Scorecard](https://api.securityscorecards.dev/projects/github.com/iainchesworthlabs/aqualink-automate/badge)](https://scorecard.dev/viewer/?uri=github.com/iainchesworthlabs/aqualink-automate)
[![Latest release](https://img.shields.io/github/v/release/iainchesworthlabs/aqualink-automate?include_prereleases&sort=semver)](https://github.com/iainchesworthlabs/aqualink-automate/releases/latest)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE.txt)

Aqualink Automate is a C++ service that connects to your pool equipment through an RS-485 serial link. It makes the equipment available on your own network. The service reads the status from the panel, and you can control the panel through these interfaces:

- a web UI
- an HTTP and WebSocket API
- MQTT, with Home Assistant discovery
- a Matter bridge for Apple Home, Google Home, Alexa, and SmartThings.

All the software operates on your own hardware. It does not send data to a vendor cloud.

To try it without a pool, open the [demo in your browser](https://iainchesworthlabs.com/aqualink-automate/demo/).

![The Aqualink Automate web dashboard — temperatures, circulation, water chemistry, and equipment controls](docs/assets/aqualink-automate-dashboard.png)

## Table of contents

- [Features](#features)
- [Quick start](#quick-start)
- [Documentation](#documentation)
- [Supported equipment and protocols](#supported-equipment-and-protocols)
- [Contributing](#contributing)
- [Changelog](#changelog)
- [License](#license)
- [Credits and references](#credits-and-references)

## Features

- Local control of your pool system over RS-485, without a cloud service.
- Two RS-485 protocols. The app controls Jandy/Zodiac (Fluidra) Aqualink RS equipment. For Pentair, it can only read IntelliFlo pumps at this time. See [supported equipment](#supported-equipment-and-protocols).
- A web UI for control and monitoring, with a light theme and a dark theme. The layout changes for phones, tablets, and desktops.
- Quick Controls, a screen with large buttons for people who only want to use the pool or the spa. See [Quick Controls](docs/usage-and-api.md#quick-controls).
- Wall panels, which show the web UI on a screen on the wall. See [Wall panels](docs/panels.md).
- Nine web UI languages: English, German, Spanish, French, Arabic, Hebrew, Japanese, Simplified Chinese, and Yiddish. The UI has full right-to-left support, and shows numbers and dates in the format of the language. You can also [add a translation](docs/CONTRIBUTING.md#contributing-translations).
- An HTTP and WebSocket API for your own integrations.
- Optional authentication and authorization. The app has local user accounts, groups, entitlements, API keys, guest access, and a kiosk PIN for shared devices. See [SECURITY.md](docs/SECURITY.md).
- MQTT, with automatic Home Assistant discovery.
- A Matter bridge. To pair the pool with Apple Home, Google Home, Alexa, or SmartThings, scan a QR code. The bridge is on by default. See [docs/MATTER.md](docs/MATTER.md).
- Connection through a USB-to-RS485 adapter or a remote serial port (serial-over-ethernet). A remote port uses RFC 2217 or raw TCP.
- Detailed status data for your Aqualink RS system.

**Security:** By default, the web server binds to `127.0.0.1` (localhost only), and authentication is off. Before you make the service available on your network, enable the identity system with `--auth-mode enabled`. Also read [SECURITY.md](docs/SECURITY.md) and the [configuration reference](docs/configuration.md).

## Quick start

Clone the repository with its submodules. Then run the build script for your platform. The script checks the dependencies, prepares vcpkg, then configures, builds, and tests the app.

```bash
git clone --recurse-submodules https://github.com/iainchesworthlabs/aqualink-automate.git
cd aqualink-automate

# Linux / macOS
./cicd/build.sh
```

```powershell
# Windows (PowerShell)
.\cicd\build.ps1
```

For prebuilt binaries, dev containers, Docker, and the full procedure to build from source, see [INSTALL.md](docs/INSTALL.md).

Each release binary and container image has a keyless [build-provenance attestation](https://docs.github.com/actions/security-guides/using-artifact-attestations). Use the attestation to make sure that a download came from the pipeline of this project:

```bash
gh attestation verify <downloaded-file> --repo iainchesworthlabs/aqualink-automate
gh attestation verify oci://ghcr.io/iainchesworthlabs/aqualink-automate:<version> --repo iainchesworthlabs/aqualink-automate
```

See [SECURITY.md > Verifying build authenticity](docs/SECURITY.md#verifying-build-authenticity) for the full procedure and the GPG signatures.

## Documentation

📖 **[Read the documentation online](https://iainchesworthlabs.com/aqualink-automate/).** The site has the same guides, with a search function.

| Guide | What it covers |
|-------|----------------|
| [INSTALL.md](docs/INSTALL.md) | Install a release, build from source, dev container, and Docker. Start here. |
| [docs/configuration.md](docs/configuration.md) | CLI options and config-file reference. |
| [docs/usage-and-api.md](docs/usage-and-api.md) | Running the service and the HTTP and WebSocket API. |
| [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md) | MQTT topics and Home Assistant discovery. |
| [docs/MATTER.md](docs/MATTER.md) | Pairing the Matter bridge into a smart-home platform. |
| [docs/hardware-rs485-connectivity.md](docs/hardware-rs485-connectivity.md) | RS-485 wiring and serial connectivity. |
| [docs/panels.md](docs/panels.md) | Select a wall panel, and connect it to Home Assistant or through a reverse proxy. |
| [docs/photo-frame-panel.md](docs/photo-frame-panel.md) | Arzopa wall panel: make an Arzopa P156W photo frame into a panel with an SD card. |
| [docs/wall-panel.md](docs/wall-panel.md) | Android wall panel: show the web interface on an Android tablet or photo frame. |
| [docs/hardware-server-automation.md](docs/hardware-server-automation.md) | Host and server hosting requirements. |
| [CONTRIBUTING.md](docs/CONTRIBUTING.md) | How to contribute code and report issues. |
| [SECURITY.md](docs/SECURITY.md) | Security policy and reporting. |
| [docs/releasing.md](docs/releasing.md) | Cutting and publishing a release. |
| [docs/ci-cd.md](docs/ci-cd.md) | CI/CD workflows and self-hosted runner configuration. |
| [docs/writing-style.md](docs/writing-style.md) | The rules for text in the app and the documentation. |
| [CHANGELOG.md](CHANGELOG.md) | Notable changes per release. |

## Supported equipment and protocols

Aqualink Automate decodes two RS-485 protocols. It selects the correct protocol automatically from the bus traffic.

- **Jandy/Zodiac (Fluidra) Aqualink RS** is the primary target. The app supports control panels, OneTouch interfaces, equipment, and the AquaPure/AquaRite salt-water chlorinator.
- **Pentair** support is partial and read-only:
  - **IntelliFlo variable-speed pumps:** the app detects the pump and shows if it operates. It also reads the speed (RPM), the power (watts), and the flow. An owner of an IntelliFlo pump published a status frame, and the values agree with it. A recording from a live system is still necessary.
  - **IntelliChlor chlorinators and IntelliCenter/EasyTouch controllers** do not work yet. There is code for the two, but it does not agree with the published message layouts. The app thus does not show the controller readings, because they can be incorrect.
  - **Control** of Pentair equipment is not available.

  If you have Pentair equipment, you can help. Attach a [serial recording](docs/RECORD_REPLAY.md) to an issue. The app identifies Pentair frames by their `0xFF 0x00 0xFF 0xA5` preamble. It looks for a Pentair frame before it looks for a Jandy frame.

Connect the panel to the host through a USB-to-RS485 adapter or a remote serial port. Remote ports use RFC2217 by default, and can also use raw TCP. For the wiring and the adapter options, see [docs/hardware-rs485-connectivity.md](docs/hardware-rs485-connectivity.md).

## Contributing

You can contribute new features and bug fixes. Open an issue in the tracker, or send a pull request. [CONTRIBUTING.md](docs/CONTRIBUTING.md) tells you how to prepare your environment and how the project works. For text, obey the [writing style](docs/writing-style.md).

## Changelog

[CHANGELOG.md](CHANGELOG.md) records the important changes. It follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## License

The licence of this project is the GNU General Public License v3.0. The full text is in [LICENSE.txt](LICENSE.txt).

## Credits and references

The [AqualinkD](https://github.com/sfeakes/AqualinkD) project by sfeakes gave the initial idea for this project. The initial goal was an equivalent app that also operates on Windows and macOS.
