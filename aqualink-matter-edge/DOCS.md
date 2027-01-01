# Aqualink Matter Bridge (Edge)

This add-on makes your pool equipment available to Apple Home and other Matter apps. It gets
the equipment from the **Aqualink Automate** or **Aqualink Automate (Edge)** add-on.

Home Assistant usually gets the equipment from the main add-on through MQTT, with more data than
Matter permits. You do not need this add-on for that.

To use Matter for Home Assistant and not MQTT, set **Connection to Home Assistant** to `matter` in
the main add-on. Then pair this bridge with Home Assistant.

**Important:** Do not pair this bridge with a Home Assistant that uses MQTT for the pool. It then
shows each device two times. See
[MQTT or Matter](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/MATTER.md#mqtt-or-matter).

## Before you start

- Install and start **Aqualink Automate** or **Aqualink Automate (Edge)**.
- Make sure that IPv6 is on in **Settings → System → Network**.
- Connect your phone to the same network as Home Assistant. Discovery often does not operate
  between different networks or VLANs.

## Pair with Apple Home

1. Start this add-on, and open its **Log** tab.
2. Find the line `Manual code` below `Matter commissioning`.
3. In the Home app, select **+ → Add Accessory → More options**. Select the bridge, and type
   the code.
4. Accept the "Uncertified Accessory" message. It shows because the bridge uses a test vendor
   ID.

The code operates only for the first pairing. To add a second system, use the share or pairing
mode function of the first one. For other apps, and for the list of devices, see the
[Matter guide](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/MATTER.md).

## Optional sensors

The home app gets the equipment and the temperatures. To add open/closed sensors for the freeze
protection, a pool problem, the service mode or the heater cooldown, open the web UI of the main
add-on and go to **Settings → Smart Home (Matter)**.

## Security

- A person on your network who has the pairing code can control the pool until the first
  pairing is complete. The code is in the log. Do not publish the log before you pair.
- This add-on uses the host network, because Matter requires it. It does not make the web UI
  available on your network.

## Problems

- **The log shows "aqualink API not ready yet".** Start the main add-on. If its web UI login is
  on, set **API key** in the configuration of this add-on.
- **The log shows an MdnsService error.** IPv6 is off on the host, or a different program uses
  the Matter port.
- **The app cannot find the bridge.** Make sure that the phone and Home Assistant are on the
  same network.
- **The Matter card in the main web UI shows "Matter disabled".** This is correct. The card
  shows only a bridge in the same container.

To remove the pairing, remove the bridge from each app. If you uninstall this add-on, you must
pair again.
