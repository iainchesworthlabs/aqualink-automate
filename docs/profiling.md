# Performance Profiling

*For developers who measure the performance of the app.*

The app has one profiling interface with three backends:

| Backend | Supplier | How the build finds it | Functions |
|---------|--------|----------------|-------------------|
| **Tracy** | open source | vcpkg port `tracy`, in each build of the app | Live timeline of frames, zones, and plots, and memory data. You can connect at any time |
| **Intel VTune** (ITT) | Intel | `find_package(VTune)` → `ittnotify.h` + `libittnotify` | ITT tasks (zones), frames, counters (plots), and markers. Full hotspot sampling on Intel CPUs |
| **AMD uProf** | AMD | `find_package(UProf)` → `AMDProfileController.h` (+ optional `AMDTActivityLogger.h`) | Resume and pause. Markers for zones and events if ActivityLogger is available |

All the code uses two factories. For the conventions, see the `backend-observability` skill.

- **In functions:** `Factory::ProfilingUnitFactory::Instance().CreateZone/CreateFrame/CreateDomain`.
- **For the process:** `Factory::ProfilerFactory::Instance().Get()->{PlotValue,Message,EmitFrameMark,AppInfo,SetThreadName,Resume,Pause}`.

If no backend is on, the factories return objects that do nothing. The calls stay valid and
have almost no cost.

## Tracy is in each build

All the presets for Windows, Linux and macOS set `ENABLE_PROFILING=ON`, so each package, the
container and the Home Assistant app contain Tracy. Only the fuzzing builds and the
[browser demo](browser-demo.md) do not contain it.

| Build | Tracy at startup |
|---|---|
| Debug | **On**. It accepts connections only from the same machine, unless you set `--tracy` |
| Release | **Off** |

To change this, use one of these methods. The first one that is set applies:

1. **Settings → Profiling → Tracy profiler** in the web UI. The change applies immediately,
   without a restart, and the app stores it in the preferences file. In the API, this is the
   field `tracy` of `PUT /api/preferences`. `null` removes the choice.
2. `--tracy true` or `--tracy false`, or the key `tracy` in the configuration file.

**Security:** Tracy has no password. While it is on, a person who can connect to its port can
read data of the app, also from its memory. Turn it on only on a network that you trust, and
turn it off after use.

When Tracy is off, no Tracy thread operates and no port is open. When it is on, it uses the
first free TCP port from `8086` to `8105`. It does not announce itself on the network. These
environment variables change the port. The app reads them each time that Tracy starts:

| Variable | Effect |
|---|---|
| `TRACY_ONLY_LOCALHOST=1` | Accept connections only from the same machine. From a different machine, use an SSH tunnel (example: `ssh -L 8086:127.0.0.1:8086 host`) |
| `TRACY_ONLY_IPV4=1` | Use only IPv4. Set it together with `TRACY_ONLY_LOCALHOST`, because Tracy otherwise listens only on `::1` if the machine has IPv6, and a connection to `127.0.0.1` fails |
| `TRACY_PORT=<port>` | Use this port |

### How the client is built

`cmake/vcpkg/overlays/tracy/` replaces the vcpkg port `tracy`, because that port has no options
for these properties of the client:

- It starts and stops when the app tells it to (`TRACY_MANUAL_LIFETIME`).
- It collects data only while a profiler is connected (`TRACY_ON_DEMAND`).
- It does not send source files or machine code (`TRACY_NO_CODE_TRANSFER`), does not broadcast
  (`TRACY_NO_BROADCAST`), and does not replace the signal handlers
  (`TRACY_NO_CRASH_HANDLER`).

`Profiling::TracySession` (`src/core/profiling/tracy_session.h`) starts and stops the client.
Use its `Use` guard for each call to Tracy, because a call after the stop is an error in Tracy.
A stop is complete when no zone is open, so the main loop completes it between two handlers.
A thread that used Tracy before a restart sends no more data after it, except for the main
thread.

## Presets for measurements

Use a `*-profiling` preset to measure a build with symbols and with optimisation:

```sh
cmake --preset config-windows-msvc-profiling      # or -linux-gcc-/-linux-llvm-/-windows-llvm-/-macos-llvm-
cmake --build  build/config-windows-msvc-profiling --target aqualink-automate
```

These presets build `RelWithDebInfo` and disable the sanitizers. Do not measure times with a
debug build. With a sanitizer, the build contains Tracy, but without the memory data, because
the sanitizer needs the memory functions.

**Tracy** has no other requirements. The build includes **VTune** and **uProf** only if it finds
their SDKs:

- **Intel VTune:** install VTune Profiler or the oneAPI Base Toolkit, or set
  `VTUNE_PROFILER_DIR`. The build also looks in
  `C:\Program Files (x86)\Intel\oneAPI\vtune\latest` and `/opt/intel/oneapi/vtune/latest`.
- **AMD uProf:** install AMD uProf, or set `AMD_UPROF_SDK_PATH`. The defaults are
  `C:\Program Files\AMD\AMDuProf` and `/opt/AMDuProf_*`. ActivityLogger (zones and markers) is
  optional. Without it, you can only resume and pause.

The output of the configure step shows which backends are available. The app also writes the
selected backend to the log at startup.

## Selecting a backend at runtime

Use `--profiler tracy|uprof|vtune` (upper or lower case). The app then starts the capture, and
adds the version and the name of the main thread. `--profiler tracy` is the same as
`--tracy true`. You cannot use the two options together.

If the build does not contain the backend, the app writes a warning to the `Profiling` channel.
Profiling then stays off. The app does not select a different backend.

```
[Profiling] Requested profiler 'VTune' is not available in this build; profiling is disabled. Compiled-in backends: [Tracy]
```

## Runtime control surface

To read the state of the profiler or to control it, use `/api/diagnostics/profiling`, or the
**Profiling** card on the Diagnostics page:

- `GET` → `{ "enabled": bool, "running": bool, "backend": "tracy", "available": ["tracy","vtune"] }`
- `POST {"action":"start"}` and `{"action":"stop"}` resume and pause the capture. If no backend
  is active, `start` selects Tracy.
- `POST {"action":"select","backend":"vtune"}` changes the backend. The build must contain it.

`enabled` tells you if the build contains a backend. `running` tells you if the capture is
active. Pause and resume use `__itt_pause` and `__itt_resume` for VTune, and `amdProfilePause`
and `amdProfileResume` for uProf. For Tracy, they start and stop the client, and open and close
its port. The app does not store this change. To store it, use the **Tracy profiler** setting.

## Measuring reply time and idle cost

`scripts/measure-runtime.py` measures the application from outside, so it needs a
release build but no profiler. It starts the application against a simulated bus on the
loopback interface and sends status messages to an emulated OneTouch. It never uses a
real bus. A run takes about 30 seconds.

```sh
python3 scripts/measure-runtime.py build/config-linux-llvm/src/aqualink-automate
```

It reports the time from each message to its acknowledgement, and the CPU use and
wake-ups per second while the bus is silent. Add `--json` for machine-readable output. On
Windows and macOS, the idle figures need the `psutil` package.

Figures before and after the removal of the polling loop (2026-12-24, Linux release build,
4-core virtual machine, mean of two runs):

| Figure | Before | After |
|--------|--------|-------|
| Reply time, median | 0.7 ms | 0.3 ms |
| Reply time, 99th percentile | 1.4 ms | 0.5 ms |
| Idle CPU, one core | 1.5 % | 0.1 % |
| Idle wake-ups per second | 900 | 6 |

## What is instrumented

- **Main loop:** one `MainLoop` frame mark for each event handler: serial data, a timer, or
  network activity. A frame includes the time that the app slept before the event. The timer
  callbacks have the zones `main -> watchdogs`, `main -> chlorinator_push` and
  `main -> command_outcomes`.
- **Protocol and serial:** `ProtocolTask::Poll`, the read and write functions, the Jandy message
  generator, and many serial port operations. The plots show serial bytes, queue length, error
  counters, and message processing time.
- **Messages:** the decode and encode functions of the Jandy and Pentair messages, and the
  detection of devices, of late replies and of a real iAqualink.
- **Devices:** each message handler of the Jandy and Pentair devices, the commands, and the
  steps of the menu goals (OneTouch) and of the writers (iAqualink).
- **Navigation:** `Navigator::OnPageUpdate`/`ComputePath`,
  `MenuModel::DetectPage`/`FindPath`, and `SpiderEngine::ProcessStep`.
- **State hubs:** `DataHub::EmitTemperatureEvent`/`EmitChemistryEvent` and
  `EquipmentHub::AddEquipment`/`AddDevice`. There are plots for temperature, chemistry, and
  `Active Devices`.
- **Services:** the schedules, the filtration run, energy, history (each database operation),
  alerts, preferences, the equipment cache, and the record of serial data.
- **Login:** the password hash, the tokens, the sessions, and the decisions on access.
- **Web and MQTT:** the connections, the HTTP route handlers, JSON generation, and MQTT publication. There are
  plots for connections and queues.

The sign-in through OpenID Connect has no zones, because a zone must not stay open while a
coroutine waits.

## Tracy workflow

The build contains only the Tracy *client*. Get the **tools** separately:
the `tracy-profiler` GUI, and `tracy-capture`, `tracy-csvexport`, and `tracy-import-*`.

The version of the tools must be the same as the version of the client, which is **v0.15.1**.
Download them from <https://github.com/wolfpld/tracy/releases/tag/v0.15.1>, or build them from
that tag. Put them in a directory on your `PATH`. The repository does not contain them. If you
change the version in `cmake/vcpkg/overlays/tracy/vcpkg.json`, also change it here.

1. Turn on **Settings → Profiling → Tracy profiler**. A release that is in use is sufficient, so
   you can examine a problem while it occurs. To see the startup, connect the GUI or
   `tracy-capture` first, and then start the app with `--tracy true`.
2. Open the Tracy GUI, type the address of the app, and connect. The capture starts when the GUI
   connects. In a container without host networking, publish port `8086`. For Home Assistant, see
   [Running as a Home Assistant add-on](homeassistant-addon.md#profile-a-live-add-on).
3. Look at the frames in `MainLoop`. Open a frame to see the zones of each subsystem. The plots
   show the queue lengths and the counters.

4. Turn the setting off.

To record without the GUI, use `tracy-capture -a <address> -o app.tracy -s 30`.

The memory data comes from global `operator new` and `delete` functions.

The Linux system of the wall panel has its own Tracy client. See "Profile the panel with Tracy"
in `panel/README.md`.

## VTune workflow (incl. AMD hosts)

You can use the ITT functions (tasks, frames, counters, markers) also on AMD CPUs, with the
software mode of VTune. Only **hardware event sampling** requires an Intel CPU.

```sh
# Software mode, with the ITT timeline
vtune -collect hotspots -knob sampling-mode=sw -- ./aqualink-automate --profiler vtune ...
```

Open the result in `vtune-gui`. The `AqualinkAutomate` ITT domain shows the zones (tasks), the
`MainLoop` frames, and the counters from `PlotValue`.

## uProf workflow

Build the app with the uProf SDK installed, and start it with `--profiler uprof`. To control the
capture, use the [runtime control surface](#runtime-control-surface). If ActivityLogger is
installed, zones and events show as markers. If not, uProf supplies only sampling.
