# Android wall panel

*For users who want to show Aqualink Automate on an Android tablet or photo frame on a wall. For other panels, see [Wall panels](panels.md).*

The wall panel is a small Android app. It shows the web interface on the full screen, and it can be the first screen after the device starts. The interface comes from your Aqualink Automate server, so an update of the server also updates the panel. The app itself has only the screens for the setup, the panel settings, and connection problems.

For an Arzopa P156W photo frame, there is also a system on an SD card that needs no Android. See [Arzopa wall panel](photo-frame-panel.md).

The app is a trial. There is no release package yet, so you build it from the source code.

## Requirements

- Android 8.0 (API level 26) or later.
- Android System WebView 108 or later. We did not examine older versions, except version 61, which is the original version on some photo frames. The interface does not show with version 61.
- A network connection to the server. If you use the Home Assistant add-on, set its `direct_access` option to on. See [Direct access](homeassistant-addon.md#direct-access).

To see the WebView version, run `adb shell dumpsys webviewupdate`.

## Build and install

You need a JDK (version 17 or later) and the Android SDK (platform 35).

```bash
cd android/wall-panel
./gradlew :app:assembleDebug
adb install app/build/outputs/apk/debug/app-debug.apk
```

The *Wall Panel* workflow also makes this package. See [CI/CD](ci-cd.md#android-wall-panel-wall-panelyml).

For a package with your own signature, set `WALL_PANEL_KEYSTORE`, `WALL_PANEL_KEYSTORE_PASSWORD`, and `WALL_PANEL_KEY_ALIAS`. Then run `./gradlew :app:assembleRelease`. Android accepts an update only if it has the same signature as the installed app.

## Set the server

When you start the app for the first time, it asks for the server. There are two methods:

- **Find the server** looks for Aqualink Automate on the ports `8080` and `8099` of each address in the local network. It examines a maximum of 254 addresses around the address of the panel. Touch a result to connect.
- **Server address** accepts an address, for example `192.168.1.10`. If you do not give a port, the panel tries `8080`, `8099`, and then `80`. For HTTPS, enter the full address, for example `https://pool.example.com`.

The panel tests the address before it saves it. If the test fails, the panel shows the reason. For example, the name is unknown, the server does not answer, or a different web server answers. **Use this address anyway** saves the address without a successful test.

**Show demo data** shows the interface with example data. Demo mode uses only files in the app, and cannot connect to a pool. The label "Demo data" stays on the screen.

If the device has root access, you can also set the address with `adb`:

```bash
adb shell "su -c 'am start -n com.iainchesworthlabs.aqualink.wallpanel/.SetupActivity --es server http://192.168.1.10:8080'"
```

## Start with the device

Android starts the selected home app when the device starts. To make the panel the home app, run:

```bash
adb shell cmd package set-home-activity com.iainchesworthlabs.aqualink.wallpanel/.PanelActivity
```

To go back to the previous home app, run the same command with the name of that app.

## Panel settings

To open the panel settings, hold the top left corner of the screen for 4 seconds. A message shows after 1 second. You can also open them from the message that shows when there is no connection.

| Setting | Function |
|---|---|
| Server | Changes the address, or starts demo mode. |
| Rotation | Uses the sensor of the device, or keeps landscape or portrait. |
| Dim the screen at night | Decreases the brightness between two times. When the screen is dim, the first touch only makes it bright for 1 minute. |
| Network settings | Opens the network settings of Android. |
| Find the USB network adapter again | Reconnects a USB network adapter that is missing after a start. The default is off. It needs root access. See [USB network adapter](#usb-network-adapter). |
| Home app | Selects the app that starts with the device. |
| Android settings | Opens the settings of Android. You need this when the panel is the home app. |

## Show Quick Controls

For a panel that all the family uses, open **Settings** in the web interface on the panel. Under **Quick Controls**, set **Start with this screen on this device**. See [Quick Controls](usage-and-api.md#quick-controls).

## If there is no connection

When the panel cannot load the interface, it shows the cause and the time of the last connection. It makes a difference between no network on the panel and no answer from the server. The panel tries again after 5 seconds, and increases the interval to a maximum of 1 minute. **Try now** starts an attempt immediately. The panel also tries immediately when its network connection returns.

When the connection stops while the interface shows, the values stay on the screen. A banner shows the time of the values, and the controls are locked. The interface connects again without a touch.

## USB network adapter

On some photo frames, a USB network adapter does not connect when the device starts. The frame tries a few times, and then its USB port goes to sleep. The adapter stays disconnected until a person removes the plug and connects it again.

If the device has root access, set **Find the USB network adapter again** to on. When there is no adapter, the panel wakes the USB ports, and the device looks for the adapter again. The panel does this until the adapter connects. It does nothing while the adapter is connected.

We found this problem and tested this method on an Arzopa P156W with an adapter that has the ASIX AX88179B chip. On this frame, the adapter operates only in the USB-A socket. The network is available approximately 1 minute after the power comes on.

## Orientation and size

The panel operates in landscape and in portrait. On a screen with a high resolution, the interface can be too small to read from a distance. To make it larger, change the display size in the Android settings, or use `adb`. For a 15.6 inch screen with 1920 × 1080 pixels, we use this value:

```bash
adb shell wm density 240
```

With this value, the full dashboard of a pool and spa system shows without a scroll in both orientations. To go back to the original size, run `adb shell wm density reset`.

## Operation

- The screen stays on.
- The panel loads the interface again each day at 04:00. It thus gets the new interface after an update of the server.
- Links to other servers do not open.
- If Android stops the browser process because memory is low, the panel starts it again.

## Security

A person who can touch the panel can use all the controls that the server permits, and can open the panel settings. To limit this, enable authentication, and select the access when you [approve the panel](SECURITY.md#wall-panels). As an alternative, use the Guest group or the [kiosk PIN](SECURITY.md#guest-scope-and-kiosk-pin-slice-3).

Many photo frames give root access to all apps, and get no security updates. Put such a device in a separate network if you can, and do not install apps that you do not trust.

## Measure the speed

`tools/wall-dashboard-trial/serve.js` serves the interface of the checkout with example data. To run the measurement, start `node serve.js` and open `/?bench` in the browser of the device. The server prints the times.
