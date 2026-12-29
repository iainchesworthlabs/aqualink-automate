# Photo frame wall panel

*For users who want to make an Arzopa P156W photo frame into a wall panel.*

The panel system is a small Linux system on an SD card. It starts the frame and shows the web interface of Aqualink Automate on the full screen. You write the card on a computer, put it into the frame, and answer four questions on the screen. No `adb`, unlock, or other tool is necessary.

The Android of the frame stays on its internal storage, and the panel system never writes to it. If you remove the card, the frame starts Android again.

![The first question on the panel: connect a cable, or set up Wi-Fi](assets/photo-frame-panel-setup.png)

## Requirements

- An Arzopa P156W, 15.6 inch, with touch. Other frames can look the same and have a different board inside. The card examines the board, and does not start Linux on a different one.
- An SD card of 2 GB or more. All data on the card is lost.
- An Aqualink Automate server on the same network. If you use the Home Assistant add-on, set a host port for `8099/tcp`. See [Home Assistant add-on](homeassistant-addon.md).
- An Ethernet cable with a USB adapter, or Wi-Fi. A cable is better for a panel that does not move.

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

1. **Touch the crosses.** This tells the panel where you touch the screen.
2. **Connect the panel.** Connect an Ethernet cable, or select **Set up Wi-Fi**. If the panel has the two, it uses the cable, and changes to Wi-Fi when the cable has no connection.
3. **Set the time zone.** The panel needs it for the clock and for the permitted Wi-Fi channels.
4. **Find Aqualink Automate.** Enter the address that you use to open Aqualink Automate on a computer, for example `192.168.1.10:8099`. Without an address, the panel shows example data.
5. **Choose the first screen.** Select the [simple screen](usage-and-api.md#simple-screen) or the dashboard. You can also turn the picture. It is horizontal unless you change it.

## Change the settings

To open the setup page, hold the top left corner of the screen for 3 seconds. The page has the network, the address, the time zone, the brightness, and the position of the picture. It also shows the version of the panel system. To answer the questions of the first start again, select **Do the first setup again**. The panel keeps the present settings until you change them. The page is in English only.

The settings are on the card. When you write the card again, you lose them. If you approved the panel in Aqualink Automate, the card also holds its key. If you lose the card, or give it to someone, remove the approval in Aqualink Automate.

## Upgrade

The card holds two systems. An upgrade goes to the system that is not in use, so the panel continues to operate. If the new system does not show the dashboard, the panel goes back to the old one.

1. Download `aqualink-automate-panel-p156w-<version>.upd` from the [releases page](https://github.com/iainchesworthlabs/aqualink-automate/releases).
2. Find the address of the panel on its setup page.
3. Send the file from a computer on the same network:

```bash
curl -T aqualink-automate-panel-p156w-<version>.upd http://<panel address>:8081/
```

The panel accepts only a file with the signature of this project. The web interface itself comes from your server, and changes when you upgrade the server.

## Solve problems

| Problem | Solution |
| --- | --- |
| The frame starts Android. | The frame did not find a correct card. Put the card in again with the power disconnected. If this does not help, write the card again. |
| The screen stays dark. | Disconnect the power for 10 seconds. If the screen stays dark after three minutes, remove the card. When Android starts, the frame is not damaged. The board is possibly a different one. |
| The panel does not find the network. | Examine the cable and the USB adapter, or set up Wi-Fi on the setup page. |
| "Waiting for Aqualink Automate" | The panel has a network, but the server does not answer. Open the same address on a computer. |
| A touch is in the wrong position. | On the setup page, select **Calibrate the touch screen**. |

## Security

- All persons who can touch the panel can use the controls of the web interface. To set limits, use the accounts of the server. See [Security](SECURITY.md).
- The card holds the Wi-Fi password. Keep the card safe, or write it again before you give it to a different person.
- The panel accepts connections only on port `8081`, for signed upgrades.

## Related guides

- To use an Android tablet, see [Android wall panel](wall-panel.md).
- To build the panel system, see the [developer notes](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/panel/README.md).
