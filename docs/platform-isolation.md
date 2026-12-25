# Platform Isolation — No OS Macros in Shared Code

*For contributors who write C++ or CMake code. These rules also apply to AI agents.*

> **Principle.** **CMake selects the code for each operating system. The preprocessor does not.**
> For each function that is different on each OS, there is *one shared header* and *one `.cpp`
> file for each OS* in `src/core/platform/<os>/`. `src/core/CMakeLists.txt` selects the files with
> `if(WIN32)`, `if(LINUX)`, and `if(APPLE)`. All other source files **must not contain OS macros**
> (`_WIN32`, `__APPLE__`, `__linux__`, `__unix__`, `__MACH__`, `_WIN64`, `__ANDROID__`,
> `__FreeBSD__`, …). A line such as `#elif !defined(__APPLE__)` must not be in the source.

CI examines this rule (see [Enforcement](#enforcement)). If you add an OS `#if` to shared code, the
build fails.

Macros for the compiler, the CPU architecture, and the version of the standard library are also not
permitted. Macros for build features are permitted in some conditions (see
[Allowed exceptions](#allowed-exceptions)). But a method without a macro is better. The
[next section](#the-preprocessor-is-the-last-resort) tells you how to select one.

## The preprocessor is the last resort

Use as few `#if` blocks as possible, and not only for the OS. Select the first method in this
list that is possible:

1. **Select the behaviour at runtime** (interface, factory, or registry). The same code compiles on
   all platforms. Use this if the alternatives can be together in one binary. Examples:
   - `Logging::Sinks::SinkRegistry` and the `Make*Sink()` factories. The app looks for journald at
     runtime with `dlopen`, so the build does not need libsystemd.
   - `ProfilingUnitFactory`. If no profiler is active, it returns an object that does nothing. The
     code that uses it thus needs no `#ifdef`.
   - `Protocol::MessageGeneratorRegistry`. It contains the Pentair generator (priority 0) and the
     Jandy generator. There is no `#if PENTAIR`.
2. **Select the source file with CMake.** Use this if the code cannot compile on all platforms, for
   example because of an OS function or header. Put one `.cpp` file for each OS in
   `src/core/platform/<os>/`.
3. **Use a preprocessor `#if`.** This is permitted only if the other two methods are not possible,
   for one of these reasons:
   - The code uses a symbol or a header that **does not exist** on the platform.
   - The feature must have **no cost when it is off** (example: the Tracy macros), and a runtime
     method cannot do this.

   Put the `#if` in the **smallest possible file**. Do not put it in shared logic, and do not use a
   negative-OS `#else`.

Before you write an `#if`, ask: *can a factory, a registry, an interface, or a CMake selection do
this?* If the answer is yes, use that method. If the answer is no, you must be able to give one of
the two reasons above.

---

## Why

There are four reasons for this rule.

1. **The compiler examines all the code.** With `#ifdef _WIN32`, MSVC does not see the code for the
   other platforms, and GCC and Clang do not see the code for Windows. This project had defects that
   only GCC found, such as heap corruption when the Boost.Log syslog sink stopped. When each OS has
   its own `.cpp` file, the compiler for that OS examines all of it.

2. **Each file has one function.** A file that calls `gmtime_r` or `ioctl(TIOCGWINSZ)` is for one
   platform, and is easy to review. A condition such as "not Apple, thus Linux" is incorrect on the
   next platform (example: BSD), and no test shows this.

3. **The information about platforms is in one place.** To see what each platform uses, read the
   `if()` blocks in CMake. You do not have to search the source.

4. **The code is easier to test and to read.** You can replace a function behind a shared header
   (`SafeCtime`, `get_terminal_column_width`, the serial `*_timeout` functions, the log sinks) in a
   test. You cannot do this with an `#ifdef` in a function.

---

## The mechanism

### OS-section directories

| Directory | Contents |
|---|---|
| `src/core/platform/windows/` | Windows code. This includes functions that only Windows has (example: `uac_elevation.cpp`). |
| `src/core/platform/posix/` | The **shared Unix** code, for Linux **and** macOS. |
| `src/core/platform/linux/` | **Only** the files that must be different on Linux. |
| `src/core/platform/macos/` | **Only** the files that must be different on macOS. |
| `src/core/platform/emscripten/` | The files for the [browser demo](browser-demo.md) (WebAssembly). The demo also uses files of `posix/`. |

Use `linux/` or `macos/` **only** if `posix/` is not possible. Examples are
`physical_serial_port_timeout.cpp` (termios and IOKit) and the log sinks (`native_log_sink.cpp`,
`journald_log_sink.cpp`).

### CMake source selection

In `src/core/CMakeLists.txt`, one `target_sources(... PRIVATE ...)` block lists the shared files.
Three more blocks add the files for each platform. Use only `if()`. **Do not use
`$<PLATFORM_ID>` or `$<CXX_COMPILER_ID>` generator expressions.**

```cmake
if(WIN32)
target_sources(libaqualink-automate PRIVATE
    platform/windows/safe_ctime.cpp
    platform/windows/get_terminal_column_width.cpp
    platform/windows/native_log_sink.cpp
    ...)
# The defines and libraries that are only for Windows are INSIDE this block:
target_compile_definitions(libaqualink-automate PUBLIC -D_WIN32_WINNT=0x0A00 -DWIN32_LEAN_AND_MEAN ...)
target_link_libraries(libaqualink-automate PUBLIC comsuppw ole32 oleaut32)
endif(WIN32)

if(LINUX)
target_sources(libaqualink-automate PRIVATE
    platform/posix/safe_ctime.cpp            # shared Unix code
    platform/posix/get_terminal_column_width.cpp
    platform/linux/physical_serial_port_timeout.cpp   # only for Linux
    ...)
endif(LINUX)

if(APPLE)
target_sources(libaqualink-automate PRIVATE
    platform/posix/safe_ctime.cpp            # the SAME file as Linux
    platform/posix/get_terminal_column_width.cpp
    platform/macos/physical_serial_port_timeout.cpp   # only for macOS
    ...)
endif(APPLE)
```

An `if(EMSCRIPTEN)` block does the same for the browser demo.

The Linux and Apple blocks **both** list the same `platform/posix/<name>.cpp` files. Each block also
lists its own files.

### Compiler / arch / stdlib concerns live in toolchains

The settings for the compiler, the linker, the standard library, and the CPU architecture are in
`cmake/toolchains/{platform}.{compiler}.toolchain.cmake`, and in the vcpkg triplets in
`cmake/vcpkg/triplets/`. Do **not** put them in the `CMakeLists.txt` files in `src/`. The only
exceptions are the defines and libraries for an OS function, and a warning option for one source file.
Put them *inside* the `if(WIN32)` block.

---

## Rules

**Do**

- **Declare** the interface in a shared header. Use `src/core/platform/<name>.h` (example:
  `safe_ctime.h`) or a header of the subsystem. Use the namespace
  `AqualinkAutomate::Platform` or the namespace of the subsystem.
- **Implement** it in `platform/windows/<name>.cpp` and `platform/posix/<name>.cpp`. Add a file in
  `platform/linux/` or `platform/macos/` **only** if this is necessary.
- **Add** each new `.cpp` file to the correct CMake block. The Linux and Apple blocks both list the
  `posix/` file.
- **Use an existing header** if possible. For example, a new function in `safe_ctime.h` needs **no**
  CMake change, because all three blocks already compile `safe_ctime.cpp`.

**Don't**

- **Do not** add an OS `#if`, `#ifdef`, or `#elif` to a shared `.cpp` or `.h` file. Put the
  different code behind a header, with one `.cpp` file for each OS.
- **Do not** use a negative-OS condition (`#else` or `#elif !defined(...)`) for "some other Unix".
  Give each OS its own CMake block.
- **Do not** use `$<PLATFORM_ID>` or `$<CXX_COMPILER_ID>` in the `CMakeLists.txt` files in `src/`.
- **Do not** put compiler, architecture, standard library, or linker settings in shared `.cpp`
  files. Put them in the toolchain files.

---

## Worked examples

**Use an existing header (no CMake change).** To format a UTC time, you need `gmtime_s` on Windows
and `gmtime_r` on Unix. Do not write an `#ifdef`. Do these steps:

1. Add `bool SafeGmTime(std::tm& out, const std::time_t& t);` to `platform/safe_ctime.h`.
2. Use `gmtime_s` in `platform/windows/safe_ctime.cpp`.
3. Use `gmtime_r` in `platform/posix/safe_ctime.cpp`.
4. Call `Platform::SafeGmTime(...)`.

**The log sinks: an example to copy.** The header `logging/sinks/sink_native.h` declares the
factories `MakeNativeSink` and `MakeJournaldSink`. They use `NativeSinkConfig`, which is the same on
all platforms (it has a POSIX `SyslogFacility` and a `WindowsEventSource`). The code is in these
files, and **none of them contains an `#if`**:

- `platform/windows/native_log_sink.cpp` (Event Log)
- `platform/{linux,macos}/native_log_sink.cpp` (syslog, os_log)

---

## Allowed exceptions

Only one type of condition is permitted in a source file:

| Type | Examples | Conditions |
|---|---|---|
| **Build feature** | `TRACY_ENABLE`, `TRACY_ON_DEMAND`, `ENABLE_PROFILING`, the sanitizer and coverage options | For an option that CMake sets. An `#if defined(TRACY_ENABLE)` around a full file is permitted. If you move code from such a file to a platform file, also use the condition there. The number of directives in each file has a limit (see [Enforcement](#enforcement)). |

For the compiler and the architecture, use these methods:

| Condition | Method |
|---|---|
| A warning of one compiler | Change the code so that the warning does not occur. If this is not possible, set the warning option for that file in CMake. Example: `/wd28251` for `tracy_memory.cpp`. |
| An intrinsic function of one architecture | Use a function of the standard library. Example: `std::this_thread::yield()`, and not `_mm_pause()`. If this is not possible, use one `.cpp` file for each architecture, and let CMake select it. |
| A test that only some platforms can run | Put it in a file with the suffix `_posix.cpp`, and add the file in the `if(LINUX OR APPLE)` block of `test/CMakeLists.txt`. |

---

## Enforcement

Two CI checks examine the source files.

**The preprocessor check** is `check_no_preprocessor.py` from `icl-common-infra`. The *Policy* job runs
it for pull requests to `develop`. It examines all the C and C++ files, which include the tests and
`src/core/platform/**`. It has two rules:

- A condition that tests the OS, the compiler, the architecture, or the version of the standard
  library is an error. There is no list of exceptions.
- The number of other directives (`#if`, `#define`, and so on) in a file must not be more than the number
  in `tools/preprocessor-baseline.json`. For a file that is not in the list, the number is zero.
  `#include`, `#pragma`, and `#error` do not count.

`tools/preprocessor-exclude.txt` lists the directories that it ignores (`deps/`, `build/`). To run it
locally, get `icl-common-infra` and use this command:

```bash
python3 ../icl-common-infra/scripts/check_no_preprocessor.py
```

If you remove directives, add `--update-baseline` to write the smaller numbers. The script does not
increase a number. If a new feature condition is necessary, increase the number in the file, and give
the reason in the pull request.

**The OS macro check** is the CI job *Platform Macros*, which runs `scripts/check-os-macros.ps1`. It fails if there is an OS macro in a
preprocessor line (`#if`, `#ifdef`, `#ifndef`, `#elif`) of a shared source file. You can also run the
script locally. This command does an equivalent search:

```bash
rg -n --pcre2 \
  -g '!src/core/platform/**' -g '!deps/**' -g '!third_party/**' \
  -g '!**/vcpkg_installed/**' -g '!build*/**' -g '!cmake/toolchains/**' \
  -g '*.h' -g '*.hpp' -g '*.cpp' -g '*.cc' \
  -e '^\s*#\s*(if|ifdef|ifndef|elif)\b.*\b(_WIN32|_WIN64|WIN32|__APPLE__|__MACH__|__linux__|__unix__|__ANDROID__|__FreeBSD__|__NetBSD__|__OpenBSD__)\b' \
  src/
```

Each result is an error. This check is mandatory for pull requests to `main` and `develop`.

**The OS macro check does not examine** `src/core/platform/**`, `cmake/toolchains/**`, `deps/**`,
`third_party/**`, `**/vcpkg_installed/**`, and `build*/**`. But also in `src/core/platform/**`, code
without OS macros is better.

---

## Remediation log

All the OS macros in shared code are now removed. This list shows how, and gives you examples:

- [x] **`src/core/http/webroute_version.cpp`**: `gmtime_s` and `gmtime_r` → `Platform::SafeGmTime` in
  `safe_ctime.h`. No CMake change.
- [x] **`src/core/scheduling/scheduler_service.cpp`**: `localtime_s` and `localtime_r` →
  `Platform::SafeLocalTime` in `safe_ctime.h`. No CMake change.
- [x] **`src/core/platform/posix/get_terminal_column_width.cpp`**: the "macOS:" and "LINUX:" prefixes →
  `Utility::PLATFORM_LOG_PREFIX`, with a `get_terminal_column_width_prefix.cpp` file in
  `platform/linux/` and `platform/macos/`.
- [x] **`src/core/logging/sinks/log_environment.cpp`**: three `#if defined(_WIN32)` conditions →
  `PlatformStderrIsTty` and `PlatformStatStderr` in `log_environment_probes.h`, with files in
  `platform/windows/` and `platform/posix/`.
- [x] **`src/core/profiling/memory/tracy_memory.cpp`**: aligned memory functions →
  `Platform::AlignedMalloc` and `AlignedFree` in `platform/aligned_alloc.h`, with files in
  `platform/windows/` and `platform/posix/`. The `_mm_pause()` conditions → `std::this_thread::yield()`.
  The `_MSC_VER` condition for warning C28251 → `/wd28251` in `src/core/CMakeLists.txt`.
- [x] **`src/core/http/server/routing/node.h`**: the `_MSC_VER` conditions for warning C26449 → a named
  `pct_string_view`, so that no `std::string_view` comes from a temporary object.
- [x] **Unit tests**: six `_WIN32` conditions → `test_secure_runtime_paths_posix.cpp`,
  `test_certificate_generation_posix.cpp`, and `test_options_app_posix.cpp`.
- [x] **`src/core/options/options_app_options.cpp`**: the registration of the Windows log source →
  `LogSourceRegistrationResult`. On Unix, `platform/posix/log_source_registration.cpp` returns
  `Unsupported`, and the shared code uses this result.
