# Performance Profiling

*For developers who measure the performance of the app.*

The app has one profiling interface with three backends:

| Backend | Supplier | How the build finds it | Functions |
|---------|--------|----------------|-------------------|
| **Tracy** | open source | vcpkg port `tracy` (always available in a profiling build) | Live timeline of frames, zones, and plots, and memory data. You can connect at any time |
| **Intel VTune** (ITT) | Intel | `find_package(VTune)` → `ittnotify.h` + `libittnotify` | ITT tasks (zones), frames, counters (plots), and markers. Full hotspot sampling on Intel CPUs |
| **AMD uProf** | AMD | `find_package(UProf)` → `AMDProfileController.h` (+ optional `AMDTActivityLogger.h`) | Resume and pause. Markers for zones and events if ActivityLogger is available |

All the code uses two factories. For the conventions, see the `backend-observability` skill.

- **In functions:** `Factory::ProfilingUnitFactory::Instance().CreateZone/CreateFrame/CreateDomain`.
- **For the process:** `Factory::ProfilerFactory::Instance().Get()->{PlotValue,Message,EmitFrameMark,AppInfo,SetThreadName,Resume,Pause}`.

If the build has no profiling, or if you did not select a backend, the factories return
objects that do nothing. The calls stay valid and have almost no cost.

## Building a profiling-enabled binary

Profiling is **off** in the `release` and `debug` presets. Use a profiling preset:

```sh
cmake --preset config-windows-msvc-profiling      # or -linux-gcc-/-linux-llvm-/-windows-llvm-/-macos-llvm-
cmake --build  build/config-windows-msvc-profiling --target aqualink-automate
```

These presets set `ENABLE_PROFILING=ON` and build `RelWithDebInfo` (optimised, with symbols).
They also disable the sanitizers. You cannot use `ENABLE_PROFILING` and `ENABLE_SANITIZERS`
together, and the configure step then stops with an error.

To enable profiling in an existing build tree, configure again with `-DENABLE_PROFILING=ON`.

### Network-hardened "diagnostic" preset

**Security:** A profiling build contains the Tracy client. Its server thread **opens a TCP port
and answers UDP discovery** on the LAN, also without `--profiler`.

If you give a diagnostic build to users, use a `*-diagnostic` preset
(`config-windows-msvc-diagnostic`, `-linux-gcc-`, …). You can then connect a profiler, but
**not** from the LAN:

```sh
cmake --preset config-windows-msvc-diagnostic
cmake --build  build/config-windows-msvc-diagnostic --target aqualink-automate
```

These presets are the same as the `*-profiling` presets, but use a `*-diagnostic` vcpkg triplet
(`cmake/vcpkg/triplets/*-diagnostic.cmake`). The triplet builds the Tracy client with two
macros:

- **`TRACY_ONLY_LOCALHOST`**: the TCP port accepts connections only from the same machine.
- **`TRACY_NO_BROADCAST`**: there is no UDP discovery.

They are compile-time macros of the Tracy library. The app, or a `-D` option on our target,
cannot set them. To connect from a different machine, use an SSH tunnel (example:
`ssh -L 8086:127.0.0.1:8086 host`).

The first configure with this preset builds all the dependencies again, because the triplet is
different. The cost of the memory hooks (see below) also applies.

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
adds the version and the name of the main thread.

If the build does not contain the backend, the app writes a warning to the `Profiling` channel.
Profiling then stays off. The app does not select a different backend.

```
[Profiling] Requested profiler 'VTune' is not available in this build; profiling is disabled. Compiled-in backends: [Tracy]
```

## Runtime control surface

To read the state of the profiler or to control it, use `/api/diagnostics/profiling`, or the
**Profiling** card on the Diagnostics page:

- `GET` → `{ "enabled": bool, "running": bool, "backend": "tracy", "available": ["tracy","vtune"] }`
- `POST {"action":"start"}` and `{"action":"stop"}` resume and pause the capture.
- `POST {"action":"select","backend":"vtune"}` changes the backend. The build must contain it.

`enabled` tells you if the build contains a backend. `running` tells you if the capture is
active. Pause and resume use `__itt_pause` and `__itt_resume` for VTune, and `amdProfilePause`
and `amdProfileResume` for uProf. They have no effect for Tracy, because its GUI controls the
capture.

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
- **Devices:** each message handler of the Jandy and Pentair devices.
- **Navigation:** `Navigator::OnPageUpdate`/`ComputePath`,
  `MenuModel::DetectPage`/`FindPath`, and `SpiderEngine::ProcessStep`.
- **State hubs:** `DataHub::EmitTemperatureEvent`/`EmitChemistryEvent` and
  `EquipmentHub::AddEquipment`/`AddDevice`. There are plots for temperature, chemistry, and
  `Active Devices`.
- **Web and MQTT:** the HTTP route handlers, JSON generation, and MQTT publication. There are
  plots for connections and queues.

## Tracy workflow

The build contains only the Tracy *client* (vcpkg port `tracy`). Get the **tools** separately:
the `tracy-profiler` GUI, and `tracy-capture`, `tracy-csvexport`, and `tracy-import-*`.

The version of the tools must be the same as the version of the client, which is **v0.14.1**.
Download them from <https://github.com/wolfpld/tracy/releases/tag/v0.14.1>, or build them from
that tag. Put them in a directory on your `PATH`. The repository does not contain them.

1. Build the app with a profiling preset, and start it with `--profiler tracy`.
2. Open the Tracy GUI and connect. The capture starts when the GUI connects.
3. Look at the frames in `MainLoop`. Open a frame to see the zones of each subsystem. The plots
   show the queue lengths and the counters.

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
