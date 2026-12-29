# Installing and building Aqualink Automate

*For persons who install a release of Aqualink Automate, or build it from source. After the installation, see the [Configuration reference](configuration.md) and [Usage and API](usage-and-api.md).*

There are three methods: install a prebuilt package, build from source, or use Docker.

## Contents

- [Pre-built binaries](#pre-built-binaries)
- [Building from source — prerequisites](#building-from-source--prerequisites)
- [Clone](#clone)
- [Build on Linux or macOS](#build-on-linux-or-macos)
- [Build on Windows](#build-on-windows)
- [CMake presets](#cmake-presets)
- [Manual CMake workflow](#manual-cmake-workflow)
- [Running tests](#running-tests)
- [Development container](#development-container)
- [Docker](#docker)

**Do you use Home Assistant OS or Supervised?** You can install Aqualink Automate as a
Home Assistant add-on. See
[Running as a Home Assistant add-on](homeassistant-addon.md).

## Linux: APT / DNF repository (recommended)

On Debian / Ubuntu / **Raspberry Pi OS** (`amd64` or `arm64`), add the signed APT
repository. This installs a `systemd` service, and you get updates with `apt upgrade`:

```bash
curl -fsSL https://iainchesworthlabs.github.io/aqualink-automate/install-apt.sh | sh
```

On Fedora / RHEL / openSUSE:

```bash
curl -fsSL https://iainchesworthlabs.github.io/aqualink-automate/install-dnf.sh | sh
```

After the installation:

1. Set your serial port in `/etc/aqualink-automate/aqualink-automate.conf`.
2. Start the service with `sudo systemctl start aqualink-automate`.

For more data, see the [Raspberry Pi guide](raspberry-pi.md). There is also a
[Docker image](#docker) for `linux/amd64` and `linux/arm64`.

### Viewing logs

By default, the app writes the log to the console, and the platform records it. No
configuration is necessary:

- **systemd**: `journalctl -u aqualink-automate`. To see only warnings and errors, use
  `journalctl -u aqualink-automate -p warning`.
- **Docker**: `docker logs <container>`.

For a log system such as Loki, CloudWatch, or Elastic, add `--log-format json`. Each line
is then one JSON object. To also keep a local file, add
`--log-file /var/log/aqualink/app.log` (see the
[Logging options](configuration.md#logging-sinks)). The security **audit trail** is
separate. See the [Security guide](SECURITY.md).

## Pre-built binaries

On Linux, we recommend the repository above. For other platforms, download the package
from the [GitHub Releases](https://github.com/iainchesworthlabs/aqualink-automate/releases) page.

| Platform | Package types | Notes |
|----------|---------------|-------|
| Windows  | `.exe` (NSIS installer), `.zip` | Run the installer, or extract the `.zip` file to a folder. You can also operate the app as a **Windows service**. See [Running as a Windows service](configuration.md#running-as-a-windows-service). |
| Linux    | `.deb`, `.rpm`, `.tgz` | For **`amd64`** and **`arm64`** (Raspberry Pi 3/4/5 and other aarch64 machines with a 64-bit OS). To find your architecture, use `dpkg --print-architecture` or `uname -m`. Install the `.deb` or `.rpm` with your package manager, or extract the `.tgz`. |
| macOS    | `.dmg`, `.tgz` | Open the disk image and move the app to your disk, or extract the `.tgz`. |

Each release file has a `.sha512` checksum file and a keyless build-provenance
attestation. If the signing key is configured, it also has a GPG signature. **Verify the
download before you install it.** This makes sure that it came from the pipeline of this
project:

```bash
gh attestation verify <downloaded-file> --repo iainchesworthlabs/aqualink-automate
```

See [SECURITY.md > Verifying build authenticity](SECURITY.md#verifying-build-authenticity) for the GPG signature and the container image.

## Building from source — prerequisites

Install these tools before you build. CI and the Docker images use the versions in the **Tested** column. We did not test versions older than the **Minimum** column.

| Tool | Minimum | Tested | Notes |
|------|---------|--------|-------|
| Git | any | — | Submodule support is necessary (vcpkg is a submodule). |
| CMake | 3.31 | 3.31.12 | The root `CMakeLists.txt` stops with an error on older versions. |
| Ninja | any | — | The generator. The build scripts do not check its version. |
| C++ compiler | C++23 support | GCC 16 / Clang 23 / MSVC (VS 2022+) | See below. |

**Important:** CMake does **not check the compiler version**. The project tests these compilers:

- **GCC 16** in the CI Linux matrix and the Docker image (`GCC_VERSION=16`). The Linux release packages use GCC 15 (see [Packaging](ci-cd.md#packaging-release-path-only)).
- **Clang 23** in the fuzzing builds and the macOS build. The Docker image has Clang 21 (`LLVM_VERSION=21`), because this is the version in the Ubuntu archive.
- **MSVC from Visual Studio 2022 or later** in CI (`windows-latest`).

Older versions of GCC and Clang are not tested. The project uses **C++23 without compiler extensions, and all warnings are errors**. If a compiler is too old, the build stops with an error.

vcpkg is a git submodule at `deps/vcpkg`. The build scripts prepare it with `-disableMetrics`. If the submodule is not there, the root `CMakeLists.txt` gets it during the configure step.

## Clone

```bash
git clone --recurse-submodules https://github.com/iainchesworthlabs/aqualink-automate.git
cd aqualink-automate
```

If you cloned the repository without `--recurse-submodules`, get the submodule:

```bash
git submodule update --init --recursive deps/vcpkg
```

## Build on Linux or macOS

`cicd/build.sh` checks the dependencies and prepares vcpkg. Then it configures, builds, and tests the app.

```bash
./cicd/build.sh                                   # default: debug; GCC on Linux, Clang on macOS
./cicd/build.sh --compiler clang --type release   # Clang release build
./cicd/build.sh --preset config-linux-gcc         # use an explicit configure preset
./cicd/build.sh --package                         # build, then make the packages
```

Flags:

| Flag | Values | Default | Description |
|------|--------|---------|-------------|
| `--preset` | any configure preset | derived from `--compiler`/`--type` | Use this preset. It overrides `--compiler` and `--type`. |
| `--compiler` | `gcc`, `clang` | `gcc` on Linux, `llvm` on macOS | `clang` uses the LLVM toolchain. macOS supports only Clang/LLVM. |
| `--type` | `debug`, `release` | `debug` | Selects the `-debug` preset or the release preset. |
| `--package` | — | off | After the build, make the packages (`pack-aqualink-automate` target). |
| `-h`, `--help` | — | — | Show the help and exit. |

If a tool is missing, the script tells you what to install:

```bash
# Ubuntu/Debian
sudo apt install build-essential cmake ninja-build git

# macOS
brew install cmake ninja llvm
```

## Build on Windows

Run `cicd\build.ps1` from PowerShell. It finds Visual Studio with `vswhere`, starts the x64 developer environment, and prepares `vcpkg.exe` if necessary. Then it configures, builds, and tests the app. It can also make the packages.

> All Visual Studio 2017 (and later) and Build Tools installations include `vswhere.exe`, at `%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe`. If you need it without Visual Studio, get it from <https://github.com/microsoft/vswhere/releases>, or use `winget install Microsoft.VisualStudio.Locator`.

```powershell
.\cicd\build.ps1                                      # default: MSVC debug
.\cicd\build.ps1 -Compiler clang -Type release        # Clang (clang-cl) release build
.\cicd\build.ps1 -Preset config-windows-msvc-debug    # use an explicit configure preset
.\cicd\build.ps1 -Package                             # build, then make the packages
```

Parameters:

| Parameter | Values | Default | Description |
|-----------|--------|---------|-------------|
| `-Preset` | any configure preset | derived from `-Compiler`/`-Type` | Use this preset. |
| `-Compiler` | `msvc`, `clang`, `llvm` | `msvc` | `clang` and `llvm` select the LLVM (clang-cl) toolchain. |
| `-Type` | `debug`, `release` | `debug` | Selects the `-debug` preset or the release preset. |
| `-Package` | — | off | After the build, make the packages (`pack-aqualink-automate` target). |

The script tells you if a tool is missing. Install the tools with [Chocolatey](https://chocolatey.org):

```powershell
choco install git cmake ninja visualstudio2022buildtools
```

## CMake presets

Presets are named `config-<platform>-<compiler>[-debug|-coverage]`. There are 12 configure presets for the app. Each one has a `build-*` preset and a `test-*` preset. Only the **Release** presets have a `pack-*` preset.

| Configure preset | Platform | Compiler | Build type | Notable flags | `build-*` | `test-*` | `pack-*` |
|------------------|----------|----------|-----------|---------------|:---------:|:--------:|:--------:|
| `config-windows-msvc` | Windows | MSVC | Release | — | yes | yes | yes |
| `config-windows-msvc-debug` | Windows | MSVC | Debug | sanitizers forced **off**, clang-tidy **on** | yes | yes | — |
| `config-windows-msvc-coverage` | Windows | MSVC | Debug | coverage on, benchmarks off | yes | yes | — |
| `config-windows-llvm` | Windows | Clang/LLVM | Release | — | yes | yes | yes |
| `config-windows-llvm-debug` | Windows | Clang/LLVM | Debug | ASan + UBSan | yes | yes | — |
| `config-linux-gcc` | Linux | GCC | Release | — | yes | yes | yes |
| `config-linux-gcc-debug` | Linux | GCC | Debug | ASan + UBSan | yes | yes | — |
| `config-linux-gcc-coverage` | Linux | GCC | Debug | coverage on, benchmarks off | yes | yes | — |
| `config-linux-llvm` | Linux | Clang/LLVM | Release | — | yes | yes | yes |
| `config-linux-llvm-debug` | Linux | Clang/LLVM | Debug | ASan + UBSan | yes | yes | — |
| `config-macos-llvm` | macOS | Clang/LLVM | Release | — | yes | yes | yes |
| `config-macos-llvm-debug` | macOS | Clang/LLVM | Debug | ASan + UBSan | yes | yes | — |

`config-emscripten` and `build-emscripten` compile the app for the [browser demo](browser-demo.md).

To get the name of the related preset, replace the `config-` prefix (for example, `config-linux-gcc` → `build-linux-gcc`, `test-linux-gcc`, `pack-linux-gcc`).

Notes about the presets:

- **`config-windows-msvc-debug` does not use sanitizers.** AddressSanitizer does not operate in an MSVC `-MDd` debug build. This preset uses clang-tidy as the static analysis check. For a Windows build with ASan and UBSan, use `config-windows-llvm-debug`.
- **Coverage presets are available only for Linux GCC and Windows MSVC.**
- **You cannot use sanitizers and profiling together.** If `ENABLE_SANITIZERS` and `ENABLE_PROFILING` are `ON`, the configure step stops with an error, because Tracy is not compatible with the sanitizers.
- **`ENABLE_NATIVE_ARCH` is off by default.** It uses more CPU instructions (for example, AVX2). Enable it only if you will use the build on the same hardware that compiled it.

The package presets use these generators. They write the packages and the SHA512 checksums to `${sourceDir}/packages`:

| Package preset | Generators |
|----------------|------------|
| `pack-windows-msvc`, `pack-windows-llvm` | `ZIP`, `NSIS` |
| `pack-linux-gcc`, `pack-linux-llvm` | `TGZ`, `DEB`, `RPM` |
| `pack-macos-llvm` | `TGZ`, `DragNDrop` |

You can use the `--package` or `-Package` flag of the build scripts. As an alternative, use the presets: `cmake --build --preset build-<p>`, then `cpack --preset pack-<p>`.

If you are a maintainer and you make a release, obey the procedure in [Releasing](releasing.md). Do not use `pack-*` manually.

## Manual CMake workflow

You can also use CMake without the build scripts. The configure step prepares vcpkg automatically, but you can also do it manually:

```bash
# Prepare vcpkg (one time only)
./deps/vcpkg/bootstrap-vcpkg.sh -disableMetrics    # Linux/macOS
```

```powershell
.\deps\vcpkg\bootstrap-vcpkg.bat -disableMetrics    # Windows
```

Then configure, build, and test with the related presets:

```bash
cmake --preset config-linux-gcc          # configure (use the preset for your platform)
cmake --build --preset build-linux-gcc   # build
ctest --preset test-linux-gcc            # run unit + integration tests
```

## Running tests

The test presets use CTest. By default, a `test-*` preset runs the **unit** tests and the **integration** tests.

```bash
ctest --preset test-linux-gcc            # all tests (unit + integration + benchmark smoke run)
```

The tests have labels. To run only some of the tests, go to the build directory and use `ctest` with a label:

| Label | CTest test name | Build target | Contents |
|-------|-----------------|--------------|----------|
| `unit` | `AqualinkAutomateUnitTests` | `testaqualink-automate` | Fast unit tests. |
| `integration` | `AqualinkAutomateIntegrationTests` | `intaqualink-automate` | Slower tests that replay fixtures and test full flows. |
| `perf` | `AqualinkAutomatePerfTests` | `perfaqualink-automate` | Google Benchmark performance tests. CTest runs them only as a smoke test. |

```bash
ctest -L unit          # unit tests only
ctest -L integration   # integration tests only
```

**CTest runs the performance tests only as a smoke test.** Each benchmark operates for approximately 1 ms. This shows that it works, but does not give useful times. To get correct times, use a Release build and run the executable directly. You can use the Google Benchmark flags:

```bash
build/config-linux-gcc/test/perfaqualink-automate --benchmark_filter=ProcessMessages
```

CI records the full results on Linux arm64. See [Benchmark results](ci-cd.md#benchmark-results).

## Development container

The repository has a Dev Container for VS Code. It uses the `dev` target of the Dockerfile, which includes GCC 16, Clang 21, clang-tidy, CMake, Ninja, and ccache. The container uses the `dev` user, and runs `.devcontainer/setup.sh` when you make it.

To use it:

1. Install [Docker](https://www.docker.com/products/docker-desktop/) and the [Dev Containers](https://marketplace.visualstudio.com/items?itemName=ms-vscode-remote.remote-containers) VS Code extension.
2. Clone the repository and open the folder in VS Code:
   ```bash
   git clone --recurse-submodules https://github.com/iainchesworthlabs/aqualink-automate.git
   cd aqualink-automate
   code .
   ```
3. When VS Code shows a message, select **Reopen in Container**. The setup script then prepares vcpkg.

Three volumes stay when you build the container again:

| Volume | Mount point | Purpose |
|--------|-------------|---------|
| `aqualink-ccache` | `/ccache` | Compiler cache (ccache). |
| `aqualink-vcpkg-cache` | `/vcpkg-cache` | vcpkg binary cache. |
| `aqualink-vcpkg` | `/src/deps/vcpkg` | vcpkg checkout. The volume prevents submodule lock problems between platforms. |

In the container, use the same commands as on the host:

```bash
cmake --preset config-linux-gcc
cmake --build --preset build-linux-gcc
ctest --preset test-linux-gcc
```

The container has the GCC toolchain and the Clang/LLVM toolchain. It also installs the C++ IntelliSense, CMake Tools, and clangd extensions.

## Docker

The Dockerfile has five stages (`base`, `dev`, `ci`, `matter-builder`, `runtime`). The default target is `runtime`. The runtime image uses `ubuntu:26.04`, and includes `tini`, Node.js 24 for the Matter bridge, and `curl` for the health check. The app uses the `aqualink` user (uid/gid 10000), which is not root. The image makes port 80 available. Its default command is `--address 0.0.0.0 --disable-https`.

**Security:** The default command binds to all interfaces and disables HTTPS. Authentication is off by default. All devices that can connect to the container can thus **control the pool equipment**. The app writes a warning at startup in this condition. Before you make the container available outside a trusted network:

1. Set a strong `--api-auth-token` (a minimum of 32 random characters), or use `--auth-mode enabled`.
2. Enable HTTPS, or put a reverse proxy with TLS in front of the container.
3. Optionally, set `--api-allowed-origin` and `--api-require-csrf-header`.
4. Limit the access to the container in your network.

If you want an open container (for example, behind a trusted reverse proxy), use `--insecure-no-auth` to stop the warning. For the options, see the [Configuration reference](configuration.md).

### Build and run the runtime image

```bash
docker build --target runtime -t aqualink-automate .
docker run -p 80:80 aqualink-automate
```

To use a physical RS-485 adapter, give the container access to the device and set the serial port. Docker sends the flags after the image name to the app:

```bash
docker run -p 80:80 --device /dev/ttyUSB0 aqualink-automate --serial-port /dev/ttyUSB0
```

Always set `--serial-port` in a container.

### Health check

The image has a Docker `HEALTHCHECK`. After 20 seconds, it gets `GET /api/health` with `curl` every 30 seconds. This endpoint does not use authentication, so the check operates with all authentication settings. Docker shows the container as `healthy` or `unhealthy`:

```bash
docker inspect --format '{{.State.Health.Status}}' <container>
```

If you change the web port, or if you use only HTTPS, also change the URL of the health check. In Compose, use the `healthcheck:` block. With `docker run`, use `--health-cmd 'curl -f http://127.0.0.1:<port>/api/health'`.

For more detail, use `GET /api/health/detailed`, which can require authentication. It returns `200` when the app is ready, and `503` while it starts. See the [API guide](usage-and-api.md).

### Docker Compose

```bash
docker compose up
```

The `app` service builds the `runtime` target, and uses the restart policy `unless-stopped`. It sets `MATTER_ENABLED=true`, stores the Matter data in the `matter-data` volume (`/data/matter`), and stores the saved setup in the `app-state` volume (`/data/state`). It uses `network_mode: host`, so it has **no** `ports:` mapping. The next section tells you why.

### Matter bridge and host networking

The image includes a **Matter bridge sidecar** (a Node.js process). It makes the pool equipment available to Apple Home, Google Home, Alexa, and SmartThings. The defaults are `MATTER_ENABLED=true`, `MATTER_STORAGE_PATH=/data/matter`, and `AQUALINK_API_URL=http://127.0.0.1:80`.

Matter uses IPv6 mDNS (UDP 5540 and 5353) to find and pair devices. The bridge network of Docker does not send this traffic. Select the method for your platform:

- **Linux, Matter enabled (recommended):** use the host network. The HTTP API and Matter are then directly on the host, so you do not use a `-p` mapping.
  ```bash
  docker run --network host -v aqualink-matter:/data/matter aqualink-automate
  ```
  `docker compose up` already uses these settings. The pairing data stays after a restart. To pair, open **Diagnostics → Matter** in the web UI and scan the QR code.
- **HTTP only, or Docker Desktop (macOS/Windows):** the host network is available only on Linux, so you cannot pair Matter from the LAN on Docker Desktop. Disable the bridge and use a port mapping:
  ```bash
  docker run -p 80:80 -e MATTER_ENABLED=false aqualink-automate
  ```
  `MATTER_ENABLED=false` is the same as the app flag `--matter false`. The app operates without the Matter sidecar.

MQTT and Matter are independent, and you can use one of them or the two. Select them in the setup of the web UI (**Settings → Pool app setup → Open setup**), or with options. To make the selection, see [MQTT or Matter](MATTER.md#mqtt-or-matter).

For more data about the bridge, see [Matter bridge](MATTER.md) and the [`matter-bridge/`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/matter-bridge/README.md) README.

### API documentation (Swagger UI)

The Compose file has an optional `swagger-ui` service in the `docs` profile. It shows the OpenAPI specification on port 8080:

```bash
docker compose --profile docs up
```

Open `http://localhost:8080` to see the API. The app also supplies the specification at `GET /api/swagger.yaml`.

---

Next, read the [Configuration reference](configuration.md) for all the options, and [Usage and API](usage-and-api.md) to operate the app. To send a change to the project, read [CONTRIBUTING.md](CONTRIBUTING.md).
