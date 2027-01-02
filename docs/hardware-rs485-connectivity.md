# RS-485 connectivity and wiring

*For pool owners who connect a server to an Aqualink RS control panel. This page tells you about the RS-485 link and the command-line options for it. For all options, see the [Configuration reference](configuration.md).*

Aqualink Automate needs a physical RS-485 connection between the control panel and the server. This page describes the two types of connection, the command-line options that select them, and the wiring between the adapter and the panel.

**Note:** The two RS-485 protocols (Jandy/Zodiac, and Pentair with partial support) use the same physical connection. The software detects the protocol on the bus automatically. For the supported equipment, see the [supported-equipment summary](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/README.md#supported-equipment-and-protocols).

## Contents

- [Serial connectivity overview](#serial-connectivity-overview)
- [Connecting a USB-2-RS485 adapter](#connecting-a-usb-2-rs485-adapter)
- [Connecting a serial-over-ethernet adapter](#connecting-a-serial-over-ethernet-adapter)
- [When the connection is lost](#when-the-connection-is-lost)
- [Serial connection guide — the wires](#serial-connection-guide--the-wires)
- [Wiring and cabling recommendations](#wiring-and-cabling-recommendations)

## Serial connectivity overview

There are two ways to connect the server to the RS Aqualink panel:

- **USB-RS485 adapter.** This is the most direct method, and it has the lowest cost. The adapter connects to a USB port of the server and to the RS-485 terminals of the panel. The software uses it as a local serial port (`--serial-port`).
- **Serial-over-ethernet adapter.** Use this method when the server is too far from the panel for a USB cable. The adapter is at the panel, and the server connects to it through the network (`--remote-serial-port`).

You can use only one method. If you set `--serial-port` and `--remote-serial-port` together, the app reports a conflict and does not start. In the code, `PhysicalSerialPortImpl` controls the local port, and `NetworkSerialPortImpl` controls the network port.

The two methods use **9600 baud, 8 data bits, no parity, 1 stop bit, and no flow control (9600 8N1)**. The Aqualink RS bus requires these settings, and you cannot change them.

In a configuration file, the key is the long name of the option without the dashes. For example, `--serial-port` becomes `serial-port`.

## Connecting a USB-2-RS485 adapter

Use `--serial-port` (short form `-s`) to select the local serial device of the adapter.

| Option | Short | Type | Default | Description |
|--------|-------|------|---------|-------------|
| `--serial-port` | `-s` | string | `/dev/ttyS0` (POSIX), `COM1` (Windows) | Local serial device for the RS-485 connection. |

**Note:** The default is usually not correct for a USB-RS485 adapter, so set this option. The adapter is usually `/dev/ttyUSB0` on Linux, or a `COMn` port (for example, `COM3`) on Windows.

The `--baudrate` option has no effect. The app always opens the bus at 9600 8N1 (see `serial_initialise.cpp`). There are no options for parity, data bits, stop bits, or flow control.

### Worked examples

Linux:

```bash
aqualink-automate --serial-port /dev/ttyUSB0   # usual USB-RS485 device on Linux
```

Windows:

```powershell
aqualink-automate --serial-port COM3   # the COM port of your adapter
```

The equivalent configuration file (`examples/config-serial.conf`):

```ini
# Physical RS-485 serial port
serial-port = /dev/ttyUSB0
```

Start the app with:

```bash
aqualink-automate --config config-serial.conf
```

## Connecting a serial-over-ethernet adapter

Use `--remote-serial-port` (short form `-r`) with the `host:port` of the adapter. When you set this option, the software uses the network and not a local serial port.

| Option | Short | Type | Default | Description |
|--------|-------|------|---------|-------------|
| `--remote-serial-port` | `-r` | string | _(unset)_ | Address of the remote serial port as `host:port`. If you set it, the app uses the network. |
| `--rfc2217` | | flag | on by default (only applies to remote ports) | Use the RFC2217 telnet serial protocol. |
| `--no-rfc2217` | | flag | off | Disable RFC2217 and use a plain socket. |
| `--rawtcp` | | flag | off | Use raw TCP for the remote serial port. |

Behavior:

- A remote port uses **RFC2217 by default**. Many serial-to-ethernet adapters support RFC2217, which also sends the serial line settings.
- If your adapter does not support RFC2217, use `--no-rfc2217`. The app then uses a plain socket.
- The app sends the serial line settings after the adapter agrees to use RFC2217. The adapter setting for this is often "Telnet" or "RFC2217".
- Read the log if the app cannot read the data. The log has a warning if the adapter:
    - refuses RFC2217
    - sends data, but does not answer about RFC2217. It is then probably set to raw TCP.
    - uses other line settings than the app asked for, for example a different baud rate. Some adapters have an option to always use their own settings.
- If the adapter asks the app to stop sending, the app discards its messages until the adapter is ready. The log shows this.
- To use raw TCP, use `--rawtcp`.
- Use only one of `--rfc2217`, `--no-rfc2217`, and `--rawtcp`. If you use more than one, the software does not start.

### Worked examples

RFC2217 (the default, shown here as an example):

```bash
aqualink-automate --remote-serial-port 192.168.1.50:8899 --rfc2217
```

Plain socket (adapter without RFC2217 support):

```bash
aqualink-automate --remote-serial-port 192.168.1.50:8899 --no-rfc2217
```

Raw TCP:

```bash
aqualink-automate --remote-serial-port 192.168.1.50:8899 --rawtcp
```

The equivalent configuration file (`examples/config-network.conf`):

```ini
# Remote serial (host:port)
remote-serial-port = 192.168.1.50:8899
rfc2217 = true
```

Start the app with:

```bash
aqualink-automate --config config-network.conf
```

To record the traffic and replay it later, see [Recording and replay](RECORD_REPLAY.md).

## When the connection is lost

If a serial connection fails, the software closes the port and opens it again. Examples are a USB adapter that you disconnect, or a network adapter that restarts. The first attempt is after approximately one second. If it is not successful, the software waits 1 second, and then doubles the time between attempts to a maximum of 30 seconds. The log shows when the connection stops, each attempt that is not successful, and when the connection operates again.

- If a network adapter loses power, it cannot close its connection. TCP keep-alive messages detect this in approximately one minute.
- The device at the other end can stay connected but send no data. For example, a serial bridge can lose its own connection to the adapter. A panel polls its bus continuously. Thus, if there is no data for 60 seconds, the software connects again, and repeats this until there is data. It writes this to the log only one time.
- If there is no data when the software starts, it detects the controller when the first data arrives.
- In these cases, the `serial` check in `GET /api/health/detailed` shows `disconnected` or `no_data`, and the `serial_comms_loss` alert is active.
- The software deletes the messages that it did not send, because the panel accepts a reply only immediately after its own message.
- If the data arrives late and in groups, the software does not reply to a message that another message already follows. The panel no longer waits for that reply, and can use it as the reply of the next address that it polls.
- A USB adapter must get the same device name again. On Linux, use the name in `/dev/serial/by-id/`, which does not change.
- The software does the same if it cannot open the port at startup. The web UI is then available, so that you can correct the connection. If the web server is disabled, the software stops.

## Late replies

**A late reply from the app can operate the wrong equipment.** The panel polls one address after the other, and a reply does not contain the address of its sender. If a reply is late, the panel uses it as the reply of the next address. If that is the address of a keypad or a spa remote, the panel can read the reply as a button.

A USB adapter usually has no such delay. A network adapter, a serial bridge, or a busy computer between the app and the panel can cause it. The app thus writes a warning in the log when it controls the pool through a network link.

The app looks for three signs of a late reply:

- The panel does not answer a Serial Adapter message that it answered before.
- The panel sends a status message to a keypad, a spa remote, or a different panel address where nothing replies.
- On a network link: the next message from the panel arrives so soon after a reply that the panel cannot have waited for that reply. This counts as a message without an answer.

**Note:** The third sign uses the speed of the bus (9600 baud). A simulator that sends its messages through TCP faster than a real bus can thus cause pauses. To use one, slow it down to the speed of the bus, or use `--jandy-disable-emulation`.

If the panel does not answer one message, the app sends no commands and no queries for 60 seconds. It still sends empty replies, which press no button, so most values continue to change.

If the panel does not answer a second message in five minutes, or if it speaks to a panel where nothing replies, the app sends nothing for 60 seconds. If this occurs again, the next pause is twice as long, to a maximum of five minutes. After ten minutes without a sign, the first pause is 60 seconds again.

In both cases, the app cancels the commands that wait, does not accept new ones, and shows the `replies_paused` alert.

On a network link, the app also does not answer a message that reached it too late. The bus is almost never silent, so a silence that the bus cannot explain shows that the link held the data back. This is a silence of 28 ms or more in the middle of a message, before a reply, or after a reply. After a message without a reply, it is a silence that is 28 ms longer than usual for that address. The panel polls again, and a command that waits goes out at that time. The log shows `the serial link held it back`. There is one exception: when the panel asks the app for a number, for example a chlorinator level, the app always answers, because the panel takes a missing number as 0. The app cannot see a delay of its own reply on the way to the panel.

On each link, the app also does not send a reply that is ready more than 20 ms after the message arrived. This occurs if the computer stops the app for a moment, for example if it is a virtual machine on a busy host. The log shows `No reply to a message, because the reply was ready only after 23 ms`. The same exception applies to a number that the panel asks for.

On a network link, the app also sends fewer messages. It reads each value from the Serial Adapter one time after it starts. While an iAqualink (a real one, or the one that the app emulates) reports the pool status, the app then sends no more routine Serial Adapter queries, because a late query is the message that is most likely to count as a button. Commands do not change. The effects are:

- The app sees a change of the temperatures and set points at the panel in approximately 20 seconds, and not in a few seconds. It sees a change of the equipment immediately, because each poll to the Serial Adapter shows the equipment lights.
- On a system with only a pool or only a spa, the app does not see a change of the second (maintenance) set point at the panel until you start the app again.
- If no iAqualink reports the status for two minutes, the app sends one query each 10 seconds. A real iAqualink can stop its reports for a long time, for example after service mode. If the panel still shows service mode to the iAqualink, the app shows the `iaqualink_stuck` alert (see [Alerts](mqtt-home-assistant.md)).
- If the panel polls no OneTouch (a real one, or the one that the app emulates), the app sends all the queries again, because only the OneTouch screen or the queries show service mode.
- While the panel is in service mode or timeout mode, the app asks the panel for its operating mode one time each second. After the first read of the values, it sends no other routine query in these modes. The answer shows when the mode ends. If the app only listens, it uses the home page of the OneTouch.
- In service mode and timeout mode, the app does not use the OneTouch menus. If the app starts in one of these modes, it reads the menus and the controller programs after the mode ends.

To send the queries at all times, use `--jandy-allow-network-queries`.

A network serial link can deliver a reply late, and the app holds back the replies that it detects as late. It cannot see each delay, so it cannot prevent each late reply. To make a delay less likely:

- Use a USB adapter on the computer that runs the app.
- Do not run heavy tasks on a computer that carries the serial link.

The app must answer a message of the panel in a few milliseconds. If the work on one message takes more than 2 ms, the log shows a warning such as `Slow message processing: took 23.00 ms, with 0.40 ms of processor time (JandyMessage_Probe)`. Compare the two times:

- **Little processor time:** the app waited, because the computer did other work or stopped the app. Look for other programs, backups, or a busy host if the app runs in a virtual machine.
- **Almost the same time:** the app itself was slow, or a virtual machine was stopped by its host. A virtual machine often cannot see that stop, and counts it as processor time. If such lines come at different messages, look at the host first. If they come at one type of message, report them.

Windows does not measure the processor time of one message, so the warning does not show it there.

To use the app as a display only, set `--jandy-disable-emulation` (in the Home Assistant add-on, `listen_only`). The app then shows the pool status, sends nothing to the panel, and cannot operate the equipment.

## Serial connection guide — the wires

**Important:** This section is based on common RS Aqualink installations. The software cannot make sure that your wiring is correct. Always read the manual of your pool equipment for the labels on your panel.

1. **Find the RS-485 connector on the control panel.** It is usually a 4-post connector at the top right. Some panels have two. The labels on the connector do not tell you the function of each wire.
2. **Identify the wires.** Standard RS-485 cable for pool equipment has four wires: Data+, Data-, Power+, and Ground-. The most common colour sequence is Green, Yellow, Black, Red. The colours and labels can be different on your installation, so read the manual of your equipment.
3. **Connect the data wires.** Connect Data+ and Data- of the USB-2-RS485 adapter to Data+ and Data- of the panel.

Some USB adapters have 3, 4, or 6 connections. The third connection is usually ground. The fourth connection is usually power.

**Caution:** Do not connect the power wire to a USB-2-RS485 adapter.

The table shows the usual installation with the standard colours:

| Wire colour  | USB-2-RS485 pin | Description | Function                  |
|--------------|-----------------|-------------|---------------------------|
| Black        | Pin A           | Data+       | Data signal line (+ve)  |
| Yellow/White | Pin B           | Data-       | Data signal line (-ve)  |
| Green        | GND             | Ground      | Common ground line        |
| Red          | Not Used        | Power       | Not Used                  |

The ground wire is optional, because RS-485 uses a differential signal. A ground wire between the server and the panel can decrease the common-mode voltage and the noise. In some installations, a ground wire can cause problems.

## Wiring and cabling recommendations

Good wiring and connections are necessary for a good signal. If the app rejects many messages because of incorrect checksums, the usual cause is a wiring problem. We recommend 24AWG twisted pair cable. This paragraph is from [RS Cable Selection](http://www.bb-elec.com/Learning-Center/All-White-Papers/Serial/Cable-Selection-for-RS422-and-RS485-Systems/Cable-Selection-for-RS-422-and-RS-485-Systems.PDF):

> The RS-422 specification recommends 24AWG twisted pair cable with a shunt capacitance of 16 pF per foot and 100 ohm characteristic impedance. While the RS-485 specification does not specify cabling, these recommendations should be used for RS-485 systems as well.

## See also

- [Configuration reference](configuration.md) — all the options.
- [Server and automation host](hardware-server-automation.md) — the machine that operates Aqualink Automate.
- [Recording and replay](RECORD_REPLAY.md) — how to record the bus traffic.
- [Supported equipment](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/README.md#supported-equipment-and-protocols) — the Jandy/Zodiac equipment, and the limits for Pentair.
