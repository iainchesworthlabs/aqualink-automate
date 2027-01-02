# Arzopa wall panel

*For users who want to make an Arzopa P156W photo frame into a wall panel. For other panels, see [Wall panels](panels.md).*

The panel system is a small Linux system on an SD card. It starts the frame and shows the web interface of Aqualink Automate on the full screen. You write the card on a computer, put it into the frame, and answer five questions on the screen. No `adb`, unlock, or other tool is necessary.

The Android of the frame stays on its internal storage, and the panel system never writes to it. If you remove the card, the frame starts Android again.

![The second question on the panel: connect a cable, or set up Wi-Fi](assets/photo-frame-panel-setup.png)

## Requirements

- An Arzopa P156W, 15.6 inch, with touch. Other frames can look the same and have a different board inside. The card examines the board, and does not start Linux on a different one.
- An SD card of 2 GB or more. All data on the card is lost.
- An Aqualink Automate server that the panel can open. If you use the Home Assistant add-on, first turn on its direct access. See [Connect to the Home Assistant add-on](panels.md#connect-to-the-home-assistant-add-on).
- An Ethernet cable with a USB adapter, or Wi-Fi. A cable is better for a panel that does not move.

### Network and power through one cable

The frame has no Ethernet socket. We tested these parts, which bring the network and the power through one Ethernet cable:

| Part | Connection |
| --- | --- |
| PoE switch or PoE injector | Puts the power on the Ethernet cable. |
| PoE splitter with a 12 V output | The power output goes to the power input of the frame. The network output goes to the USB adapter. |
| USB Ethernet adapter with the ASIX AX88179B chip | Goes to the **USB-A** socket of the frame. If the adapter has a USB-C plug, use a USB-C to USB-A adapter. |

- Before you connect the splitter, compare it with the label on the power supply of the frame. The voltage and the polarity must be the same. The splitter must supply the same current or more.
- Use the USB-A socket. The adapter did not operate in the USB-C socket.
- The panel system also has drivers for other adapters, such as those with a Realtek RTL8152 or RTL8153 chip. We did not test them.

You can also use the power supply of the frame, and connect only the network adapter.

### Wi-Fi

The frame that we tested has only 2.4 GHz Wi-Fi. The panel connects to networks with a WPA2 password, and to networks without a password. It does not connect to a network that has only WPA3, or that needs a user name.

## Write the card

1. Download `aqualink-automate-panel-p156w-<version>.img.xz` from the [releases page](https://github.com/iainchesworthlabs/aqualink-automate/releases).
2. Open [Raspberry Pi Imager](https://www.raspberrypi.com/software/) or balenaEtcher.
3. Select the downloaded file. In Raspberry Pi Imager, this is **Use custom**.
4. Select the SD card, and write it. If the program asks for its own settings, such as a user name or Wi-Fi, select **No**.
5. Disconnect the power of the frame.
6. Put the card into the frame, and connect the power.

Use only the file for the P156W. Some cards for Rockchip devices are "update cards", which overwrite the internal storage of a frame. This card is not one of them.

## First start

The first start continues for approximately one minute. The panel reads the firmware of its touch chip from the Android on the internal storage, and keeps it on the card.

1. **Touch the crosses.** This tells the panel where you touch the screen. There are six crosses, one after the other. Touch the middle of each one with one finger. If the touches do not fit together, the panel asks for them again.
2. **Select your language.** The panel uses it for these questions, for Quick Controls, and for the dashboard.
3. **Connect the panel.** Connect an Ethernet cable, or select **Set up Wi-Fi**. If the panel has the two, it uses the cable, and changes to Wi-Fi when the cable has no connection.
4. **Set the time zone.** The panel needs it for the clock and for the permitted Wi-Fi channels.
5. **Find Aqualink Automate.** Enter the address that you use to open Aqualink Automate on a computer, for example `192.168.1.10:8099`. Select **http** or **https**. The port of the Home Assistant add-on uses **http**, unless you turned on `https` for it. Before you select **https**, read [Select http or https](panels.md#select-http-or-https). Without an address, the panel shows example data.
6. **Choose the first screen.** Select [Quick Controls](usage-and-api.md#quick-controls) or the dashboard. You can also turn the picture. It is horizontal unless you change it.

![The first question on the panel: the language](assets/arzopa-panel-language.png)

![The page to enter the address, with the buttons http and https and a keyboard](assets/arzopa-panel-address-entry.png)

The panel tests the address and shows the result. If there is no connection, it shows the reason. See [Reasons for no connection](#reasons-for-no-connection).

![The fourth question on the panel: the address of Aqualink Automate, and if it answers](assets/arzopa-panel-address.png)

![The last question on the panel: the first screen and the position of the picture](assets/arzopa-panel-first-screen.png)

If you selected Quick Controls, the panel then shows the equipment that it found. Select the equipment to show, and touch **Use this screen**. The server keeps this selection for all devices.

If the login of the app is on, the panel does not ask for this. Sign in on a computer as an administrator, and make the selection in **Settings > Quick Controls**. Until then, the panel shows the equipment that it finds by itself.

![The first use of Quick Controls: a list of the equipment, with switches for each one](assets/webui-simple-setup.png)

## Use the panel

- After 10 minutes without a touch, the screen becomes dark. The first touch only makes it bright, and does not press a button. You can change the time on the setup page.
- Quick Controls comes back after 5 minutes without a touch, if it is the first screen. To see all the controls, touch **All controls**.
- If the server does not answer, the panel shows "Waiting for Aqualink Automate" and the reason. It opens the first screen when the server answers.
- If the panel shows example data, a bar at the bottom of each page tells you. The buttons then control no equipment. To enter the address of your server, touch **Connect to the pool app** on the bar.

## Change the settings

There are three methods to open the setup page of the panel:

- On Quick Controls, touch **Panel setup**.
- In the other parts of the web interface, go to **Settings → This wall panel**, and select **Open panel setup**.
- Hold the top left corner of the screen for 2 seconds. A bar shows how long to hold. This also operates when the server does not answer.

![The Settings view on the panel. The card "This wall panel" is at the top, and the bar for the example data is at the bottom](assets/arzopa-panel-example-data.png)

**Pool app setup**, also in **Settings**, is a different setup. It changes the server, and not the panel.

The top of the setup page tells you if the panel is connected to Aqualink Automate, and the reason if it is not. Below it are the connection, the screen, the language and the time zone, and the maintenance. Touch a line with an arrow to change its value. To go back, touch **Open the dashboard**.

To answer the questions of the first start again, select **Do the first setup again**. The panel keeps the present settings until you change them. You can also change the language in the web interface, in **Settings → Appearance → Language**. The change is for this panel only. The setup page uses the light or dark mode that you select in the web interface.

![The setup page, with the state of the connection at the top, and four groups of settings](assets/arzopa-panel-settings.png)

If the panel is slow, **Tracy profiler** helps a developer to find the cause. It is off. While it is on, other devices on your network can connect to it without a password and can read data of the panel, so turn it on only on a network that you trust, and turn it off after use.

The settings are on the card. When you write the card again, you lose them. If you approved the panel in Aqualink Automate, the card also holds its key. If you lose the card, or give it to someone, remove the approval in Aqualink Automate.

## Accept your own certificate

If your server uses a certificate from your own authority, the panel does not know this authority. The setup page then shows **Look at the certificate**.

1. On a computer that you trust, open the address of the server in a browser, and open the details of its certificate.
2. On the panel, touch **Look at the certificate**.
3. On the computer, find the certificate with the same name. Compare the SHA-256 fingerprint with the one on the panel.
4. If they are the same, touch **The fingerprint is the same, accept it**. The panel opens the dashboard after some seconds.

![The page to compare the certificate, with its name, date and SHA-256 fingerprint](assets/arzopa-panel-certificate.png)

If the fingerprint is different, do not accept it. A different device possibly answers in place of your server.

The panel accepts the authority only for the address in the settings. If you change the host name, the port, or from `https` to `http`, the panel forgets the authority. The panel still examines the dates of the certificate and the name in it. To remove the authority, touch **Remove** on the setup page.

If the server has a self-signed certificate, the panel accepts only that certificate. When the server gets a new one, do these steps again.

## Upgrade

The card holds two systems. An upgrade goes to the system that is not in use, so the panel continues to operate. Your settings stay. The web interface itself comes from your server, and changes when you upgrade the server.

The panel looks for a new version on GitHub once each day, but it installs a version only when you tell it to. You can do this on the panel, or in Aqualink Automate.

### Upgrade on the panel

1. Open the setup page of the panel. When there is a new version, its number is at the top, below the title.
2. Touch the version.
3. Touch **Install the new version**. The installation needs some minutes, and you can close the page during that time. At the end, the panel starts again.

If a download stops, the panel continues it. If the new system does not show the dashboard correctly in two starts, the panel goes back to the system from before. The same page then tells you about it.

To stop the daily connection to GitHub, set **Look each day** to **Off**. Then the panel looks for a new version only when you touch **Look for a new version**.

To also get versions that are for tests, such as `0.18.0-rc.10`, set **Test versions** to **On**. If the panel has such a version now, this is the default.

![The page for the software of the panel, with a new version](assets/arzopa-panel-upgrade.png)

### Upgrade from Aqualink Automate

Use this to give the panel the same version as the app, for example after an upgrade of the app. It operates from a phone or a computer.

1. In the web interface, go to **Settings**. The card **Kiosks and wall panels** shows each panel with its version and its network address, and tells you if it is older than the app.
2. Select **Upgrade to …**. The panel gets the request in less than one minute, and the card shows the progress.

![The card Kiosks and wall panels in Settings, with a panel that is older than the app](assets/webui-settings-wall-panels.png)

The panel gets the file from GitHub itself, so it needs an internet connection. It installs only a version that is newer than its own. If the login of the app is on, only an administrator sees this card, and only an [approved panel](panels.md#approve-a-wall-panel) is in it. A panel with a version before this function is not in the list. Upgrade it one time on the panel, or [with a file](#upgrade-without-the-internet).

### Upgrade without the internet

The panel needs a connection to `api.github.com` and `github.com` to find and get a new version. If it has none, use a computer on the same network:

1. Download `aqualink-automate-panel-p156w-<version>.upd` from the [releases page](https://github.com/iainchesworthlabs/aqualink-automate/releases).
2. Find the address of the panel on its setup page.
3. Open `http://<panel address>:8081` in the browser of the computer, and select the file.

For a script, `curl -T <file> http://<panel address>:8081/` does the same.

The panel accepts only a file with the signature of this project, and only a file for this frame.

### Go back to the previous version

Open the setup page, touch the version, and touch **Go back**. The panel starts again with the previous version. If that version does not start correctly, the present one comes back.

### Recover a panel that does not start

The panel does this by itself when it can: after three starts without a dashboard or a setup page, it changes to the other system on the card.

If the page does not respond, you can do the same by hand. Disconnect the power before the dashboard is there. Do this three times, and then let the panel start. The fourth start uses the other system.

If this does not help, [write the card again](#write-the-card). This removes the settings. The Android system of the frame is never changed, so the frame also starts Android when you remove the card.

## Solve problems

| Problem | Solution |
| --- | --- |
| The frame starts Android. | The frame did not find a correct card. Put the card in again with the power disconnected. If this does not help, write the card again. |
| The screen stays dark. | Disconnect the power for 10 seconds. If the screen stays dark after three minutes, remove the card. When Android starts, the frame is not damaged. The board is possibly a different one. |
| The panel does not find the network. | Examine the cable and the USB adapter, or set up Wi-Fi on the setup page. |
| "Waiting for Aqualink Automate" | The panel has a network, but no connection to the server. Read the reason on the page, and see [Reasons for no connection](#reasons-for-no-connection). |
| "Connection to server lost" | The page comes through a proxy that does not pass WebSocket connections. See [Use a reverse proxy](panels.md#use-a-reverse-proxy). |
| The panel shows a login. | Select **Connect a wall panel**, and approve the code on a different device. See [Approve a wall panel](panels.md#approve-a-wall-panel). |
| The panel asks for an approval after each start. | The panel system on the card is too old to keep the approval. [Upgrade](#upgrade) it. |
| The clock is wrong. | The panel gets the time from the internet (UDP port 123). Examine the firewall, and the time zone on the setup page. |
| The dashboard does not come after an upgrade. | Wait for 15 minutes. The panel goes back to the system from before. If it does not, see [Recover a panel that does not start](#recover-a-panel-that-does-not-start). |
| A touch is in the wrong position. | On the setup page, open **Touch screen**, and select **Calibrate the touch screen**. If the calibration is not successful, the panel keeps the one from before. |
| Letters appear, or buttons operate, that you did not touch. | On the setup page, open **Touch screen**, and do the [touch test](#do-the-touch-test). A usual cause is the power adapter. |

### Do the touch test

The touch test shows if the panel feels touches that do not come from your finger. On the setup page, open **Touch screen**, and touch the eight circles, one after the other, with one finger.

- Green dots show your touches. If they are not in the circles, calibrate the touch screen.
- Orange squares show touches without a finger. The panel ignores them if they are very short, or if they come together with your finger. Other false touches can operate a button. Electrical noise from a power adapter can cause them, so connect the panel to a different 12 V power adapter and do the test again.

### Reasons for no connection

The setup page shows why the panel cannot connect to the server.

![The setup page when the server does not answer, with the reason at the top](assets/arzopa-panel-no-answer.png)

| Reason on the page | Solution |
| --- | --- |
| "The name … was not found." | The page shows the DNS server that the panel asked. Add the name to that DNS server, or enter the IP address. |
| "… is on the network, but nothing answers on port …" | Examine the port. For the add-on, make sure that `direct_access` is on. If the address is a name, compare the IP address on the page with the address of your server. See [the address of the proxy](panels.md#the-address-of-the-proxy). |
| "… does not answer on port …" | Make sure that the address is correct and that the server is on. If the panel is in a separate network, examine the firewall. |
| "The server answers, but its certificate …" | The panel does not trust the certificate. The page tells you why. If the authority is your own, see [Accept your own certificate](#accept-your-own-certificate). |
| "The server answers, but it does not send the certificate of its authority." | Give the server or the proxy a file with the complete chain (often `fullchain.pem`), not only its own certificate. |
| "The server does not accept http on this port. Select https." | Enter the address again, and select **https**. |
| "The server answers on port …, but not with https. Select http." | Enter the address again, and select **http**. |
| "A server answers, but it is not Aqualink Automate, or it is still starting" | Wait for one minute. If the message stays, examine the port, because a different program possibly uses it. |

## Security

- All persons who can touch the panel can use the controls of the web interface. To set limits, see [Select who can use the panel](panels.md#select-who-can-use-the-panel).
- The card holds the Wi-Fi password. Keep the card safe, or write it again before you give it to a different person.
- The panel accepts connections on port `8081`, for signed upgrades. It tells its version to your Aqualink Automate server two times a minute. It connects to GitHub once each day to look for a new version, and sends no data about you or your pool. To stop this, set **Look each day** to **Off** on the page for the [upgrade](#upgrade). If you turn on **Tracy profiler**, it also accepts connections on ports `8086` and `8087`, without a password.

## Related guides

- To connect a panel to Home Assistant or through a proxy, see [Wall panels](panels.md).
- To use an Android tablet, see [Android wall panel](wall-panel.md).
- To build the panel system, see the [developer notes](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/panel/README.md).
