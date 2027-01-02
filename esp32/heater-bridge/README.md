# Heater bridge

*For developers. Both heaters are still simulated. Do not connect it to a pool or to a heater.*

An ESP32-S3 that answers the AquaLink panel as one Jandy JXi heater (address `0x68`) and runs two heaters behind it: a heat pump through a dry contact, and a gas heater as a boost for the spa. It has its own web page for settings, maintenance and a console.

## Parts

| Folder | Contents |
|---|---|
| `core/` | The protocol, the heating rules, the safety guard, the mock heaters and the commands. Plain C++, with no code for the board |
| `main/` | The board: tasks, panel link, contacts, network, web server, USB, settings and timing records. `esp32s3/`, `esp32c6/` and `qemu/` hold what differs, and CMake selects it |
| `web/index.html` | The web page. The board, the emulator and the bench tool serve the same file |
| `emulator/` | The same `core/` as a program for a PC, with the web page and a serial port |
| `test/` | Tests of `core/` |
| `tools/` | `bench.py` joins a board on USB to the AquaLink emulator. `board_check.py` and `emulator_demo.py` test a board |

## Emulator on a PC

```bash
cmake -S emulator -B /tmp/emulator -G Ninja && cmake --build /tmp/emulator
/tmp/emulator/heater-bridge-emulator               # http://127.0.0.1:8090, with its own small panel
/tmp/emulator/heater-bridge-emulator --port COM5   # answers the panel on a serial port
```

With a port it only listens, until **Pool panel** in the web page permits it to answer. Use it only with the virtual pair of the AquaLink emulator, never with the link of a real pool. It takes a local serial port only, not a network address. `--settings <file>` keeps the settings.

## Tests

```bash
cmake -S test -B /tmp/heater-bridge -G Ninja && cmake --build /tmp/heater-bridge
ctest --test-dir /tmp/heater-bridge
```

## Build for the board

Needs ESP-IDF 5.5.1. The module is an ESP32-S3-WROOM-1-N16R8 (16 MB flash, 8 MB PSRAM). The ESP32-C6 of the first trial still builds with `esp32c6` in place of `esp32s3`.

```bash
idf.py -D IDF_TARGET=esp32s3 build flash -p <port>
```

PSRAM error correction is on. It permits 85 °C in place of 65 °C, and takes 1/16 of the memory.

### In Espressif's chip emulator

The same firmware runs in Espressif's QEMU 9.2.2. Only the network and the contact read-back differ, and the PSRAM is of another type, because QEMU fails with the real one.

```bash
idf.py -B build-qemu -D IDF_TARGET=esp32s3 -D HEATER_BRIDGE_QEMU=1 \
  -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.esp32s3;sdkconfig.qemu" build
```

QEMU has no exact time. It proves the program, not the reply time. Its small panel does not work, because QEMU does not join the pins of two UARTs.

## Two cores

| Core | Work | Priority |
|---|---|---|
| 1, safety | Guard, each 10 ms: the only code that closes a contact | 24 |
| 1, safety | Panel link: a reply 0.5 ms to 10 ms after the request, or none | 22 |
| 1, safety | Heating rules, each 100 ms | 10 |
| 0, all else | Wi-Fi, Ethernet, web page, USB, flash, demonstration | |

No task on core 0 can interrupt a task on core 1. The cores share copies of the state and a queue for commands, and no locks that core 1 waits for. Program code runs from PSRAM (`CONFIG_SPIRAM_XIP_FROM_PSRAM`), because a write to the flash would otherwise stop both cores. A crash in any part restarts the whole chip, which opens both contacts.

The ESP32-C6 has one core, so there the priorities alone keep the order.

## Safety

The ESP32 comes before the heaters' own protection and never replaces it. All of these stop both heaters:

| Stop | Limit | Ends |
|---|---|---|
| Heating rules do not run | 500 ms | By itself |
| Panel silent | 12 s (the rules stop after 10 s) | By itself |
| Water temperature not known | 15 s (the rules stop after 10 s) | By itself |
| Water too hot | 41 °C, or 33 °C while the heat pump is on | By itself |
| A contact stays closed after the guard opened it | 500 ms | A person, `reset_safety` |
| Restarts after a fault | 3 | A person, `reset_safety` |

- The guard also makes a pulse for an external watchdog circuit. Without the pulse, that circuit must release both relays.
- A heater that stopped waits 5 minutes before it starts again, also after a restart.
- A new board only listens. It answers after a person starts that in the installation check, and not if another heater uses the address.
- Real contacts can close only for the real panel link, never in a demonstration.
- Gas never gets a set point above 40 °C, and is for the spa only. The heat pump stops at its limit (30 °C at first, at most 32 °C).
- A gas lockout, or 90 seconds without data, opens the gas cut-off. Only a person can permit gas again.

## Pins of the ESP32-S3

`main/esp32s3/pins.h` is the reference.

| Function | GPIO |
|---|---|
| AquaLink RS-485: send, receive, direction (high = send) | 17, 18, 8 |
| Contacts: heat pump, gas | 21, 47 |
| Read-back: heat pump, gas (low = closed) | 39, 11 |
| Watchdog pulse | 1 |
| Panel link light | 43 |
| Ethernet W5500: clock, MISO, MOSI, select, interrupt, reset | 12, 13, 14, 15, 16, 7 |
| Demonstration, leave open | 3, 48 |
| Reserved: gas heater data | 9, 10 |
| Reserved: heat pump data, temperature sensors, inputs, button | 4 to 6, 2, 41 and 42, 40 |

## Web page and API

Each board has its own PIN and setup password, made at the first start. Connect USB, run `tools/bench.py`, and type `label` in the console to read them. Who can see the page can read everything. Each change needs the PIN in the header `X-Pin`.

| Request | Answer |
|---|---|
| `GET /api/state` | Everything that the page shows |
| `GET /api/history` | Temperature and heater history |
| `GET /api/bus?after=<n>` | Messages of the panel and the replies, from number `n` |
| `GET /api/settings` | The settings as commands. To restore them, send each line |
| `GET /api/trace` | Timing record |
| `POST /api/command` | One command, such as `gas_from 38`. `help` in the console lists them |
| `POST /api/update` | A firmware file. Refused while a heater is on |

After an update the board must run well for 60 seconds. If it restarts before that, the old version starts again. Updates are not signed yet, and the PIN goes over the network as plain text.

`tools/bench.py` serves the page over USB without the panel messages, the copy of the settings and the update.

## AquaLink emulator with a board

```bash
python tools/bench.py --board COM9 --serial-number <serial number> --panel COM5
```

The tool refuses each other panel port, so that it cannot open the link of a real pool.

## Tracy

The board keeps its last 1,500 zones in the Chrome trace format, because the Tracy client needs more internal memory than the chip has:

```bash
tracy-import-chrome heater-bridge-trace.json heater-bridge.tracy
```

## Before it can run real heaters

- A driver for the data plug of the gas heater
- The board with relays, read-back and watchdog circuit, and a test of each safety stop on it
- Signed updates, and a sign-in that does not send the PIN as plain text
- A licensed person for the work on the gas heater and on mains cables
