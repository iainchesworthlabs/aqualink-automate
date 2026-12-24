# Aqualink Automate

Local control of Jandy/Zodiac (Fluidra) Aqualink RS pool controllers over RS-485 — Web UI, HTTP API, MQTT, and a Matter bridge, with no cloud service required.

<!-- Build & code health -->
[![CI](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/ci.yml/badge.svg)](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/ci.yml)
[![Code Scanning](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/automated-codescanning.yml/badge.svg)](https://github.com/iainchesworthlabs/aqualink-automate/actions/workflows/automated-codescanning.yml)
[![Quality Gate Status](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&metric=alert_status)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate)
[![Coverage](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&metric=coverage)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate)
[![Security Rating](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&metric=security_rating)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate)
[![Maintainability Rating](https://sonarcloud.io/api/project_badges/measure?project=iainchesworth_aqualink-automate&metric=sqale_rating)](https://sonarcloud.io/summary/new_code?id=iainchesworth_aqualink-automate)
<!-- Supply chain & project meta -->
[![OpenSSF Scorecard](https://api.securityscorecards.dev/projects/github.com/iainchesworthlabs/aqualink-automate/badge)](https://scorecard.dev/viewer/?uri=github.com/iainchesworthlabs/aqualink-automate)
[![Latest release](https://img.shields.io/github/v/release/iainchesworthlabs/aqualink-automate?include_prereleases&sort=semver)](https://github.com/iainchesworthlabs/aqualink-automate/releases/latest)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE.txt)

Aqualink Automate is a C++ service that talks to your pool equipment over an RS-485 serial link and exposes it on your own network. It reads status from the panel and lets you control it through a built-in Web UI, an HTTP and WebSocket API, MQTT (with Home Assistant discovery), and a Matter bridge for Apple Home, Google Home, Alexa, and SmartThings. Everything runs on hardware you own; nothing is sent to a vendor cloud.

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

- Local control of your pool system over RS-485, with no cloud service required.
- Two RS-485 protocols recognised on the wire: Jandy/Zodiac (Fluidra) Aqualink RS, with full control, and Pentair, currently limited to reading IntelliFlo pumps. See [supported equipment](#supported-equipment-and-protocols).
- A built-in web user interface for control and monitoring, responsive from phone to desktop (bottom tab bar on phones, hamburger drawer on tablets, full inline navigation on desktop) with a light and dark theme.
- The web UI speaks nine languages (English, German, Spanish, French, Arabic, Hebrew, Japanese, Simplified Chinese, Yiddish) with full right-to-left support and locale-aware formatting — and [community translations are easy to add](docs/CONTRIBUTING.md#contributing-translations).
- HTTP and WebSocket API for custom integrations.
- Opt-in authentication and authorization: local user accounts and groups with fine-grained entitlements, scoped API keys, anonymous guest browsing, and kiosk PIN elevation for shared terminals — see [SECURITY.md](docs/SECURITY.md).
- MQTT publishing with Home Assistant auto-discovery.
- A Matter bridge so the pool can be paired into Apple Home, Google Home, Alexa, or SmartThings by scanning a QR code. On by default — see [docs/MATTER.md](docs/MATTER.md).
- Connectivity over a physical USB-to-RS485 adapter or a remote serial port (serial-over-ethernet) using RFC2217 or raw TCP.
- Detailed status reporting for your Aqualink RS system.

**Security:** By default the web server binds to `127.0.0.1` (localhost only) and authentication is off. Enable the identity system with `--auth-mode enabled` (first-run wizard, users/groups/entitlements, API keys, guest and kiosk access) before exposing the service on your network — review [SECURITY.md](docs/SECURITY.md) and the [configuration reference](docs/configuration.md).

## Quick start

Clone the repository (with submodules) and run the build script for your platform. The scripts validate dependencies, bootstrap vcpkg, and run configure, build, and test.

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

For pre-built binaries, dev containers, Docker deployment, and the full build-from-source walkthrough, see [INSTALL.md](docs/INSTALL.md).

Every release binary and container image carries a keyless [build-provenance attestation](https://docs.github.com/actions/security-guides/using-artifact-attestations) (and a GPG signature), so you can confirm a download really came from this pipeline and not a tampered build:

```bash
gh attestation verify <downloaded-file> --repo iainchesworthlabs/aqualink-automate
gh attestation verify oci://ghcr.io/iainchesworthlabs/aqualink-automate:<version> --repo iainchesworthlabs/aqualink-automate
```

See [SECURITY.md > Verifying build authenticity](docs/SECURITY.md#verifying-build-authenticity) for the full walkthrough.

## Documentation

📖 **[Read the documentation online](https://iainchesworthlabs.github.io/aqualink-automate/)** — the same guides below, rendered and searchable.

| Guide | What it covers |
|-------|----------------|
| [INSTALL.md](docs/INSTALL.md) | Install a release, build from source, dev container, and Docker. Start here. |
| [docs/configuration.md](docs/configuration.md) | CLI options and config-file reference. |
| [docs/usage-and-api.md](docs/usage-and-api.md) | Running the service and the HTTP and WebSocket API. |
| [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md) | MQTT topics and Home Assistant discovery. |
| [docs/MATTER.md](docs/MATTER.md) | Pairing the Matter bridge into a smart-home platform. |
| [docs/hardware-rs485-connectivity.md](docs/hardware-rs485-connectivity.md) | RS-485 wiring and serial connectivity. |
| [docs/hardware-server-automation.md](docs/hardware-server-automation.md) | Host and server hosting requirements. |
| [CONTRIBUTING.md](docs/CONTRIBUTING.md) | How to contribute code and report issues. |
| [SECURITY.md](docs/SECURITY.md) | Security policy and reporting. |
| [docs/releasing.md](docs/releasing.md) | Cutting and publishing a release. |
| [docs/ci-cd.md](docs/ci-cd.md) | CI/CD workflows and self-hosted runner configuration. |
| [CHANGELOG.md](CHANGELOG.md) | Notable changes per release. |

## Supported equipment and protocols

Aqualink Automate decodes two RS-485 wire protocols and selects the right one automatically from the traffic on the bus:

- **Jandy/Zodiac (Fluidra) Aqualink RS** — the primary target: control panels, OneTouch interfaces, equipment, and the AquaPure/AquaRite salt-water chlorinator.
- **Pentair** — partial support, read-only:
  - **IntelliFlo variable-speed pumps** are detected, and their running state is reported. RPM, watts and flow are decoded, checked against a status frame published by an IntelliFlo owner; a recording from a live system is still needed.
  - **IntelliChlor chlorinators and IntelliCenter/EasyTouch controllers** do not work yet. Code exists for both, but it does not match the published message layouts, so controller readings are withheld rather than shown wrong.
  - **Control** of Pentair equipment is not available.

  If you have Pentair equipment, a [serial recording](docs/RECORD_REPLAY.md) attached to an issue helps complete this. Pentair frames are recognised by their `0xFF 0x00 0xFF 0xA5` preamble, and the Pentair message generator is registered ahead of the Jandy one so it can lift a Pentair frame out of the buffer before Jandy processing runs.

Connect the panel to the host through a physical USB-to-RS485 adapter or a remote serial port. Remote ports default to RFC2217 and can also use raw TCP. For wiring details and adapter options, see [docs/hardware-rs485-connectivity.md](docs/hardware-rs485-connectivity.md).

## Contributing

Contributions are welcome — new features and bug fixes alike. Open an issue in the tracker or send a pull request. See [CONTRIBUTING.md](docs/CONTRIBUTING.md) for how to get set up and what the project is working toward.

## Changelog

Notable changes are recorded in [CHANGELOG.md](CHANGELOG.md), which follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## License

This project is licensed under the GNU General Public License v3.0. The full text is in [LICENSE.txt](LICENSE.txt).

## Credits and references

This project was influenced by sfeakes' [AqualinkD](https://github.com/sfeakes/AqualinkD). The original goal was a variant that also runs on Windows and macOS.
