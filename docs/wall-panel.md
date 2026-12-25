# Android wall panel

*For users who want to show Aqualink Automate on an Android tablet or photo frame on a wall.*

The wall panel is a small Android app. It shows the web interface on the full screen, and it can be the first screen after the device starts. The interface comes from your Aqualink Automate server, so the panel has no screens of its own to update.

The app is a trial. There is no release package yet, so you build it from the source code.

## Requirements

- Android 8.0 (API level 26) or later.
- Android System WebView 108 or later. We did not examine older versions, except version 61, which is the original version on some photo frames. The interface does not show with version 61.
- A network connection to the server. If you use the Home Assistant add-on, set a host port for `8099/tcp`. See [Home Assistant add-on](homeassistant-addon.md).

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

When you start the app for the first time, it asks for the address of the web interface, for example `http://192.168.1.10:8080`. To change the address later, hold the top left corner of the screen for 5 seconds.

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

## Operation

- The screen stays on.
- If the server does not answer, the panel shows a message and tries again. The interval increases from 5 seconds to 1 minute.
- The panel loads the interface again each day at 04:00. It thus gets the new interface after an update of the server.
- Links to other servers do not open.
- If Android stops the browser process because memory is low, the panel starts it again.

## Security

A person who can touch the panel can use all the controls that the server permits. To limit this, enable authentication and use the kiosk PIN or the Guest group. See [Security](SECURITY.md#guest-scope-and-kiosk-pin-slice-3).

Many photo frames give root access to all apps, and get no security updates. Put such a device in a separate network if you can, and do not install apps that you do not trust.

## Measure the speed

`tools/wall-dashboard-trial/serve.js` serves the interface of the checkout with example data. To run the measurement, start `node serve.js` and open `/?bench` in the browser of the device. The server prints the times.
