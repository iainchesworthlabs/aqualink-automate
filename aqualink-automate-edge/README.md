<!-- GENERATED from ../aqualink-automate — do not edit; see scripts/gen-homeassistant-edge-addon.ps1 -->

> **Edge (beta) channel.** Tracks the newest prerelease. For the stable channel install **Aqualink Automate** instead.

# Home Assistant Add-on: Aqualink Automate

Run [Aqualink Automate](https://github.com/iainchesworthlabs/aqualink-automate) as a
Home Assistant add-on. You get pool automation over RS-485 with Home Assistant MQTT
discovery. The Supervisor operates the container, so you do not use Docker.

See [DOCS.md](DOCS.md) for installation and configuration.

## About this add-on

This add-on uses the multi-arch container image that the project publishes to GHCR. It
adds only two items to that image: the Home Assistant `bashio` helper, and a small
`run.sh` script. The script changes the add-on options into command-line flags for the
app. The add-on supports `aarch64` and `amd64` hosts.
