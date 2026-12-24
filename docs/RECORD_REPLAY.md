# Serial record / replay

*For contributors who record RS-485 data and replay it, for development or as a test fixture. For the options, see [docs/configuration.md](configuration.md). For the API routes, see [docs/usage-and-api.md](usage-and-api.md).*

The app can **record** the raw RS-485 data to a capture file. Later, it can **replay** the
file as an alternative to a serial port. The two functions use the same format, so you can
replay a recording without a conversion. You can also use it as a test fixture.

- Recorder: `src/core/developer/recording_serial_port_impl.cpp`
- Replayer: `src/core/developer/mock_serial_port_impl.cpp` (`HandleFileRead` / `DecodeReplayLine`)

This page shows the options with their dashes (example: `--replay-filename`). In the
configuration file, use the same name without the dashes (`replay-filename`).

---

## 1. Record against real hardware

To record, the app must have a *real* serial port. Set the port and the path of the capture file:

```bash
# Physical RS-485 adapter
aqualink-automate --serial-port /dev/ttyUSB0 --record-serial session.cap

# Network adapter (RFC 2217)
aqualink-automate --remote-serial-port 192.168.1.50:6638 --rfc2217 --record-serial session.cap
```

The app adds the data to `session.cap` when it arrives. It also records the data that the app
sends (see R and W below). It writes each line immediately, so the file is usable also if the
process stops suddenly.

You cannot use `--record-serial` and `--replay-filename` together.

## 2. Replay a capture

A replay does not use hardware. `--replay-filename` operates only if you also use these
options:

- `--dev-mode`.
- `--profiler <tool>`, with `tracy`, `uprof`, or `vtune`. A usual build does not contain a
  profiler, and the option then has no effect. But it must be there.
- **Each** `--loglevel-<channel> <severity>` option. The 18 channels are `certificates`,
  `coroutines`, `developer`, `devices`, `equipment`, `exceptions`, `main`, `messages`,
  `mqtt`, `navigation`, `options`, `platform`, `profiling`, `protocol`, `scraping`,
  `serial`, `signals`, and `web`. The severities are `trace`, `debug`, `info`, `notify`,
  `warning`, `error`, and `fatal`.

**Important:** the command `aqualink-automate --dev-mode --replay-filename session.cap`
**fails**, because it does not have `--profiler` and the log levels.

This is a full command, the same as in `playwright.config.ts`:

```bash
aqualink-automate \
  --dev-mode \
  --replay-filename session.cap \
  --profiler tracy \
  --loglevel-certificates info \
  --loglevel-coroutines info \
  --loglevel-developer info \
  --loglevel-devices info \
  --loglevel-equipment info \
  --loglevel-exceptions info \
  --loglevel-main info \
  --loglevel-messages info \
  --loglevel-mqtt info \
  --loglevel-navigation info \
  --loglevel-options info \
  --loglevel-platform info \
  --loglevel-profiling info \
  --loglevel-protocol info \
  --loglevel-scraping info \
  --loglevel-serial info \
  --loglevel-signals info \
  --loglevel-web info
```

The app decodes the **R** data as if it came from a real device.

**Tip:** Use a script to make the 18 log level options. The Playwright configuration does
this.

### Replay pacing

A real bus supplies data at a fixed speed, but a file does not. By default, the replay thus
operates at approximately the speed of the bus.

The app has a **frame loop** that operates each subsystem one time in each frame. In a replay,
the loop uses a fixed period, and reads one block of serial data in each frame. The read
itself never waits, so the decoding is the same as with a real port.

If there is no fixed period, a long capture can fill the circular buffer, and the app loses
all the data except the end.

| Option | Short | Type | Default | Description |
|--------|-------|------|---------|-------------|
| `--replay-frame-period` | | `uint32` (ms) | `15` | Time for each frame. `0` = no fixed period (as fast as possible). |
| `--replay-speed` | | `double` | `1.0` | Changes the period: `>1` is faster, `<1` is slower. Example: `--replay-speed 10` is approximately 1.5 ms for each frame. |

In these examples, `--loglevel-... info` is the 18 log level options from the full command
above.

```bash
# Default: approximately 15 ms for each frame
aqualink-automate --dev-mode --replay-filename session.cap \
  --profiler tracy --loglevel-... info   # ... = the 18 --loglevel-<channel> info options

# 10 times faster (fixed period, no buffer overflow)
aqualink-automate --dev-mode --replay-filename session.cap \
  --profiler tracy --loglevel-... info \
  --replay-speed 10

# No fixed period, as fast as possible
aqualink-automate --dev-mode --replay-filename session.cap \
  --profiler tracy --loglevel-... info \
  --replay-frame-period 0
```

The fixed period applies only to `--replay-filename`. It does not apply to real serial ports,
or to the replay harness of the unit tests.

For all the developer options, see [docs/configuration.md](configuration.md).

---

## 3. Capture file format

A capture is a UTF-8 text file:

```
# Serial recording started at: Sun Jun 08 12:00:00 2026
# Format: [timestamp_ms] direction byte|byte|byte|...
# Direction: R=read (from device), W=write (to device)
#
[       142] R 0x10|0x02|0x50|0x14|0x76|0x10|0x03
[       310] W 0x10|0x02|0x50|0x11|0x28|0x9b|0x10|0x03
```

The types of line are:

| Line                              | Meaning                                             | In a replay |
|-----------------------------------|-----------------------------------------------------|-----------|
| `# ...`                           | Comment or header                                   | ignored   |
| *(blank)*                         | Space                                               | ignored   |
| `[<ts>] R 0x##\|0x##\|...`         | Data that the app **read from** the device          | **used**  |
| `[<ts>] W 0x##\|0x##\|...`         | Data that the app **wrote to** the device           | ignored   |
| `0x##\|0x##\|...`                  | Old format, without a time or a direction           | **used**  |

- `<ts>` is the number of milliseconds since the start of the recording. The replay does not
  use it (see [Replay pacing](#replay-pacing)).
- Each byte is `0x##` (two hexadecimal digits). The separator is `|`.
- **The replay ignores `W` lines,** because they are the old output of the app and not input.
- If one byte in a line is incorrect, the replay ignores only that byte.

---

## 4. Use a capture as a test fixture

Put the capture in `test/fixtures/`. CMake copies this directory to the directory of the test
executables. For an example, see `test/fixtures/sample_session.cap`. It contains the
identification and the status of an AquaRite SWG, and puts a chlorinator into the DataHub.

To load a capture, use `test/unit/support/unit_test_loadfixture.h`:

```cpp
#include "support/unit_test_loadfixture.h"
#include "support/unit_test_mockreplayharness.h"

// (a) Get only the bytes (R lines). This uses the same reader as --replay-filename:
std::vector<uint8_t> bytes = Test::LoadFixture("fixtures/sample_session.cap");

// (b) Or replay through the full Jandy decoder and examine the state:
Test::MockReplayHarness harness;
auto device_id = std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(0x50));
auto& swg = harness.AddDevice<Devices::AquariteDevice>(device_id);

Test::ReplayFixture(harness, "fixtures/sample_session.cap");   // = LoadFixture + harness.Replay

BOOST_REQUIRE_EQUAL(harness.DataHub()->Chlorinators().size(), 1u);
BOOST_CHECK_EQUAL(harness.DataHub()->SaltLevel().value(), 3200.0);
```

The functions are in `AqualinkAutomate::Test`:

- `std::vector<uint8_t> LoadFixture(const std::string& path)` returns the bytes. If the file
  is missing, it throws `std::runtime_error`.
- `std::vector<uint8_t> ReplayFixture(MockReplayHarness&, const std::string& path)` calls
  `LoadFixture` and then `harness.Replay(...)`. It returns the bytes.

Relative paths start at the working directory of the test. Absolute paths do not change.

### Recording a fixture from a session you captured

A file from `--record-serial` (section 1) has the correct format. Copy it to `test/fixtures/`
and load it with `LoadFixture`. The test
`test/unit/protocol/test_record_replay_roundtrip.cpp` examines this sequence.

You can also record on a **running** system (see section 5, and the recording routes in
[docs/usage-and-api.md](usage-and-api.md)).

---

## 5. Record at runtime, and get the file back

`--record-serial` records from startup, to a path that you select. On the **Diagnostics page**
of the web UI, you can start and stop a recording at any time. This is usually better if you
can cause the problem again on a running system.

### Where those captures go

The app writes these recordings to one directory, `--capture-directory`. The default is
`captures` in the working directory.

- The `filename` (in the UI, or in `POST /api/diagnostics/recording`
  `{"action":"start","filename":"..."}`) must be a **`*.cap` name without a path**. The server
  returns `400` for path separators, drive letters, `..`, control characters, and quotes. A
  client thus cannot write to other files on the machine.
- The app makes the directory at the first recording.
- These rules do **not** apply to `--record-serial`. The app uses that path without a change.

If you do not have a shell on the machine, set `--capture-directory` to a directory that you
can open. The **Home Assistant add-on** uses `--capture-directory /config/captures`. On the
host, this is `/app_configs/aqualink_automate/captures` (`/addon_configs/...` before Supervisor
2026.07). You can open it with the Samba or File editor add-on. See
[docs/homeassistant-addon.md](homeassistant-addon.md).

### Getting the capture off the machine

The **Serial Recording** card on the Diagnostics page lists the captures on the server (name,
size, time). Each one has a **Download** button. You can also use the API:

```bash
# List the captures
curl -s http://<host>/api/diagnostics/recording/captures

# Download one capture
curl -sOJ http://<host>/api/diagnostics/recording/captures/session.cap
```

The download route uses the **same** rules for names as the recording route. It supplies only
captures from the capture directory, and does not follow symbolic links to other directories.

If a capture is larger than **64 MiB**, the server returns `413`. A capture of this size is a
recording of many hours. Copy it directly from the capture directory.

The file has the format in section 3. You can use it with `--replay-filename`, or as a fixture
in `test/fixtures/`.
