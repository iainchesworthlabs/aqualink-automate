# Heater bridge (trial)

*For developers. This is a trial with simulated heaters. Do not connect it to a pool or to a heater.*

An ESP32-C6 that answers the AquaLink panel as one Jandy JXi heater (address `0x68`) and runs two heaters behind it: a heat pump through a dry contact, and a gas heater as a boost for the spa. Both heaters are mocks for now.

## Parts

| Folder | Contents |
|---|---|
| `core/` | The protocol, the heating rules, the mock heaters and the commands. Plain C++, with no code for the board |
| `main/` | The board: the real-time reply loop, USB, web server, network, settings and timing records |
| `web/index.html` | The web page. The board and the bench tool serve the same file |
| `test/` | Tests of `core/`, and a simulator that runs it on a PC |
| `tools/bench.py` | Joins the board to the AquaLink emulator, and shows the web page on the PC |
| `tools/app_demo.py` | Joins the simulator to the Aqualink Automate app on one simulated link, and checks that the app shows what the bridge does |

## Test and run without a board

```bash
cmake -S test -B /tmp/heater-bridge -G Ninja && cmake --build /tmp/heater-bridge
ctest --test-dir /tmp/heater-bridge
python3 tools/bench.py --simulate /tmp/heater-bridge/heater_bridge_simulator   # http://127.0.0.1:8090
```

## Test it with the app

```bash
python3 tools/app_demo.py --simulate /tmp/heater-bridge/heater_bridge_simulator --app <path of aqualink-automate>
```

This takes less than a minute, on Linux only. Add `--alerts` to check the heater fault alert too (2 minutes, and a version after 0.18.0-rc.10). The app listens and sends nothing. Use `--part pages` to open both web pages and try it by hand.

To check a run with the AquaLink emulator, start `bench.py` with `--log <file>`, and then play that file into the app with `app_demo.py --replay <file> --app <path>`. The app does not have to be on the PC of the emulator.

## Build and use the board

Needs ESP-IDF 5.5.1 with the tools for `esp32c6`.

```bash
idf.py build flash -p COM9
python tools/bench.py --board COM9 --serial-number <serial number of the board>
```

Add `--panel COM5` to use the AquaLink emulator as the panel, through its virtual pair of ports. The tool refuses each other port, so that it cannot open the link of a real pool.

The pins are in `main/pins.h`. Without the emulator, a small panel on the same chip asks the questions over a second UART. It uses the same two pins, so no transceiver may be connected to them.

## The reply loop

The panel takes a late reply for the answer of the next device. The loop therefore answers 0.5 ms to 10 ms after the last byte, or not at all.

- The interrupt runs from RAM and gives each byte its time.
- The loop has a higher priority than everything except the Wi-Fi driver. It uses no locks and no dynamic memory, and it reads the heater status from one atomic word.
- The **Install** page shows the gaps, measured on the board and as the small panel sees them. **Load test** keeps the processor busy at the same time.

## Tracy

The Tracy client does not fit on this chip: it needs more memory than the 512 KB that the ESP32-C6 has. The board keeps its last 1,500 zones, and `GET /api/trace` gives them in the Chrome trace format. Tracy's import tool makes a Tracy file:

```bash
tracy-import-chrome heater-bridge-trace.json heater-bridge.tracy
```

## Safety rules in the code

- Both contacts are open at the start, after a restart, and 10 seconds after the last message of the panel.
- A new board only listens. It answers after a person starts that in the installation check, and not if another heater uses the address.
- Gas is for the spa only and never gets a set point above 40 °C.
- A gas lockout, or 90 seconds without data, opens the gas cut-off. Only a person can permit gas again.
- Above the limit of the heat pump (a setting, 30 °C at first, at most 32 °C) gas heats alone. This is normal and not reported as a fault.
- An optional rule lets gas help when the heat pump alone would need too long. It uses the measured rise of the water temperature, and it is off at first.
- The panel sees a fault for a heater that is silent, does not start, or is locked out until a person permits it again.
- A heat pump that reaches its own set point is no fault. One that stops for another reason has 5 minutes to start again.
- A heater that stopped waits 5 minutes before it starts again.

## Before it can run real heaters

The gas heater needs a real driver for its data plug, and a separate hardware watchdog for the cut-off relay. The network needs a wired connection, the setup password and the PIN need a place on a label, and the web page needs TLS or a sign-in that does not send the PIN as plain text. A licensed person must do the work on the gas heater and on mains cables.
