# CI/CD pipelines and self-hosted runners

*For maintainers of the GitHub Actions workflows. This page describes the workflows, their triggers and jobs, the shared build workflow, and the self-hosted runners. For the release procedure, see [docs/releasing.md](releasing.md). For the rules for branches and pull requests, see [CONTRIBUTING.md](CONTRIBUTING.md).*

## Workflow set

This table has all the workflows and composite actions in `.github/`, and the related scripts.

| File | Kind | Purpose |
|------|------|---------|
| `.github/workflows/ci.yml` | Workflow | Build, test, end-to-end tests, and Docker check for pull requests and the merge queue. |
| `.github/workflows/_build.yml` | Reusable workflow (`workflow_call`) | The shared configure, build, test, and package matrix. `ci.yml` and `release.yml` use it. |
| `.github/workflows/_check-runners.yml` | Reusable workflow (`workflow_call`) | Examines if a self-hosted runner is available. `_build.yml`, `ci.yml`, `release.yml`, `fuzzing.yml`, and `automated-codescanning.yml` use it. See [Self-hosted runners](#self-hosted-runners) and [ci-self-hosted-runners.md](ci-self-hosted-runners.md). |
| `.github/workflows/release.yml` | Workflow | For a `v*` tag: build the packages, publish the Docker and Home Assistant add-on images, create the GitHub release, and publish the APT and DNF repositories. |
| `.github/workflows/publish-repos.yml` | Reusable workflow (`workflow_call`) + dispatch | Publish the signed APT and DNF repositories to `gh-pages`. `release.yml` starts it after the release. You can also start it manually for a tag. |
| `.github/workflows/suggest-version.yml` | Workflow | Adds a comment with a suggested version to the pull request that prepares a release (a `chore/release-*` branch). It never creates a tag. |
| `.github/workflows/automated-codescanning.yml` | Workflow | CodeQL (C/C++ and JavaScript/TypeScript), SonarCloud, and MSVC code analysis. Runs each night for `develop`, and not on pull requests. |
| `.github/workflows/cache-prune.yml` | Workflow | Deletes the Actions caches that no workflow can use. |
| `.github/workflows/trivy.yml` | Workflow | Trivy scan of the runtime container image (OS packages and Node dependencies). The results are in the Security tab. |
| `.github/workflows/osv-scanner.yml` | Workflow | OSV-Scanner check of the declared dependencies for known vulnerabilities, with the vcpkg C++ manifest. The results are in the Security tab. |
| `.github/workflows/scorecard.yml` | Workflow | OpenSSF Scorecard check of the supply-chain security. The results are in the Security tab. |
| `.github/workflows/fuzzing.yml` | Workflow | A libFuzzer run with a time limit for the parsers that read data that is not trusted (RS-485, JSON, configuration, web, and authentication). Runs each week, and on pull requests that change the parsers. The Scorecard Fuzzing check uses it. See [fuzzing.md](fuzzing.md). |
| `.github/workflows/dependabot-auto-merge.yml` | Workflow | Puts Dependabot pull requests that are not major updates in the merge queue, if the secret `MERGE_QUEUE_TOKEN` is there. |
| `.github/workflows/strip-footers.yml` | Workflow | Removes attribution footers from pull requests, issues, comments, and reviews. |
| `.github/workflows/docs.yml` | Workflow | Builds and examines the site for pull requests that change it, with a preview. A push to the branch `site` publishes it to `https://iainchesworthlabs.com/aqualink-automate/`. See [Docs site](#docs-site-docsyml). |
| `.github/workflows/browser-demo.yml` | Workflow | Builds and tests the [browser demo](browser-demo.md). See [Browser demo](#browser-demo-browser-demoyml). |
| `.github/workflows/publish-site.yml` | Workflow | Copies a change to the product pages from `develop` to the branch `site`. The change is thus published before the next release. |
| `.github/workflows/homeassistant-addon.yml` | Workflow | Examines the Home Assistant add-on (YAML, shellcheck, translations, generated Edge channel, version) for pushes and pull requests that change it. |
| `.github/workflows/ha-companion.yml` | Workflow | Examines the Home Assistant companion package (`homeassistant/companion/`): yamllint, entity names in `entity-manifest.json`, and `check_config` in the official Home Assistant container. |
| `.github/workflows/wall-panel.yml` | Workflow | Builds, tests, and lints the Android wall panel (`android/wall-panel/`). See [Android wall panel](#android-wall-panel-wall-panelyml). |
| `.github/workflows/photo-frame-panel.yml` | Workflow | Builds the SD card image of the photo frame panel (`panel/`) and runs its tests. See [Photo frame panel](#photo-frame-panel-photo-frame-panelyml). |
| `.github/actions/panel-image` | Composite action | Installs the tools and builds the panel image. `photo-frame-panel.yml` and `release.yml` use it. |
| `.github/actions/setup-cpp-toolchain` | Composite action | Installs the compiler and the build tools for the platform. |
| `.github/actions/setup-vcpkg-cache` | Composite action | Sets up and restores the vcpkg binary cache of the operating system. A job with a different triplet gives a `binary-cache-name`, to have its own cache. |
| `.github/actions/build-demo` | Composite action | Compiles the app to WebAssembly and assembles the browser demo. `browser-demo.yml` and `docs.yml` use it. |
| `.github/rulesets/`, `.github/repo-settings.json` | Repository settings | The rules for the branches and tags, and the merge queue. An owner applies them with `admin/apply.sh` of `icl-common-infra`. See [Branches and the merge queue](#branches-and-the-merge-queue). |
| `tools/ci/plan_ci.py` | Script (CI job `changes`) | Decides if a run must build. See [When CI builds](#when-ci-builds). |
| `.github/toolchain-versions.json` | Version pins | The major versions of GCC and LLVM, the minimum MSVC toolset, and the version of Emscripten. See [setup-cpp-toolchain behavior](#setup-cpp-toolchain-behavior). |
| `scripts/run-msvc-code-analysis.ps1` | Script (nightly `CodeScanning_MSVCCodeAnalysis` job) | Runs MSVC C++ Code Analysis (`cl.exe /analyze`) for each source file in `compile_commands.json` of the Release build. It then makes one SARIF file. See [MSVC code analysis driver](#msvc-code-analysis-driver). |
| `scripts/check-vcpkg-cleanup.ps1` | Script (CI job *vcpkg Disk Hygiene*) | Fails if `VCPKG_INSTALL_OPTIONS` is not in the `core` preset, if a preset does not inherit `core`, or if a workflow uses the option as a `-D` argument. See [vcpkg disk hygiene](#vcpkg-disk-hygiene). |
| `.github/actions/ensure-gcovr` | Composite action | Makes `gcovr` available on `PATH`, and installs it if necessary. Run it **before** the configure step of a coverage preset. With `ENABLE_COVERAGE`, `CodeCoverage.cmake` stops at *configure* time with `gcovr not found!` if there is no `gcovr`. |

`ci.yml` and `release.yml` use the same build definition (`_build.yml`). A pull request and a release thus run the same tests.

### Shared infrastructure (icl-common-infra)

Some jobs use workflows and actions from [icl-common-infra](https://github.com/iainchesworthlabs/icl-common-infra), which all the repositories of the organisation share. Each `uses:` line has the commit, with the tag in a comment. To change all of them to a new tag, check out that tag and run:

```bash
python3 tools/ci/repin.py --infra ../icl-common-infra --version v0.1.N
```

For the parts that this repository uses, and the parts that it does not use yet, see [docs/design/icl-template-adoption.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/design/icl-template-adoption.md).

## Branches and the merge queue

`develop` is the default branch, and all pull requests go into it. `main` is the last released commit. `release.yml` moves it forward with the token of the release bot, and no person merges into it.

| Ruleset (`.github/rulesets/`) | What it does |
|---|---|
| `develop-protection` | A change to `develop` requires a pull request and the check **CI Status**. No person can delete the branch or change its history. |
| `merge-queue-develop` | A pull request goes into `develop` through the merge queue, with a merge commit. The queue tests one pull request at a time. |
| `main-release-only` | Only the release bot can move `main`, and only forward. |
| `tags` | A `v*` tag cannot move to a different commit. |

The template of `icl-common-infra` uses squash commits, and tests four pull requests in the queue together. This repository uses other values to decrease the number of CI runs:

- **Merge commits.** To use one CI run for more than one change, we combine branches locally in one integration branch, and open one pull request for it. A squash would put all these changes in one commit. The queue also needs a merge commit to find the earlier run (see [When CI builds](#when-ci-builds)).
- **One pull request at a time.** If the queue tests more, and the first one fails, the other runs have no value.

To put a pull request in the queue, select **Merge when ready**. If the run in the queue fails, GitHub removes the pull request from the queue, and `develop` does not change.

## ci.yml

`ci.yml` builds a branch only when it has a pull request into `develop`. It runs again in the merge queue.

### Triggers

```yaml
on:
  pull_request:
    branches: ["develop"]
  merge_group:
  push:
    branches: ["develop"]
  schedule:
    - cron: '37 9 * * 6'
  workflow_dispatch:
```

If you push to a branch that has no open pull request, no CI runs. A new push to a pull request cancels the current run of that pull request. Other runs are not cancelled.

### When CI builds

A full run uses four operating systems and takes more than one hour. The job `changes` runs `tools/ci/plan_ci.py`, which prevents a second build of the same files:

| Event | What runs |
|---|---|
| Pull request | The full run. For a change to the documentation only, no build. |
| Merge queue | No build, if the pull request run tested the same files. If not, the full run. |
| Push to `develop` | No build, if the pull request run or the queue run tested the same files. If a vcpkg dependency changed, the full run, because only `develop` can save a cache that all branches can use. |
| Each week, and manual | The full run. The weekly run makes the vcpkg caches again if GitHub deleted them. GitHub deletes a cache that no run uses for seven days. |

The files are the same if the branch of the pull request contains the newest `develop`. **Thus, merge `develop` into your branch before the last CI run.** The queue then adds less than one minute. If the branch is behind `develop`, the queue does the full run on the merged code.

The script uses an earlier run only if all these conditions are true. If one is false, or if there is an error, CI builds.

- The merge commit has the same files (git tree) as the pull request branch, and `develop` is in the history of that branch.
- The run is from this repository, and not from a fork. It is a maximum of 48 hours old.
- **CI Status** and the Linux build were successful in that run.

The quick checks (`zizmor`, `i18n-catalogs`, `platform-macros`, and `vcpkg-cleanup`) run for each event.

### Jobs

| Job | Runs on | What it does |
|-----|---------|--------------|
| `changes` | `ubuntu-latest` | Runs `tools/ci/plan_ci.py` (see [When CI builds](#when-ci-builds)) and its tests. These files have no effect on the binary: `docs/**`, `overrides/**`, `tools/docs/**`, `mkdocs.yml`, `docs.yml`, `publish-site.yml`, `LICENSE`, and `*.md`. All other files are code. The large jobs below run only if `build == 'true'`. |
| `branch-name` | `ubuntu-latest` | Only for pull requests. The branch must have the name `<type>/<name>` with a permitted commit type. The job also accepts `dependabot/**` (see [CONTRIBUTING.md](CONTRIBUTING.md#branch-naming)). Part of `ci-status`. |
| `policy` | `ubuntu-24.04` | Only for pull requests. Static checks from `icl-common-infra`: branch name, text of commits and pull requests, pinned actions, the preprocessor rule (see [platform-isolation.md](platform-isolation.md#enforcement)), and the changelog fragment. The job reads the text of the pull request from the API. If you edit that text, run the job again. The job reads the labels from the event that started the run. If you add `no-changelog` after that, a second run of the job does not see it: the label has an effect from the next push. |
| `commit-identity` | `ubuntu-latest` | Only for pull requests from this repository. Runs `tools/ci/check_commit_identity.py`. The author and the committer of each commit must be the owner, with Dependabot as a permitted author and GitHub as a permitted committer (see [CONTRIBUTING.md](CONTRIBUTING.md#commit-identity)). Part of `ci-status`. |
| `zizmor` | `ubuntu-24.04` | Security analysis of the workflows and composite actions. Fails if there is a problem of medium severity or higher. |
| `dependency-scan` | `ubuntu-latest` | Only for pull requests. Fails if the change adds a dependency with a known vulnerability of moderate severity or higher. |
| `build-and-test` | Matrix of operating systems (see [_build.yml](#_buildyml)) | Uses `_build.yml` without packages. Configures, builds, and runs the full test suite on Linux, Windows, and macOS. |
| `e2e-ui` | `ubuntu-26.04` | Downloads the installation from `build-and-test`, and does not compile again. The runner must have the same glibc as the runner that built it, or a newer one. The shared self-hosted runners have different Ubuntu versions (26.04 and 24.04), so this job always uses the newest image. Then runs the Playwright tests of the web UI one time for each mode (see the table below). |
| `matter-bridge` | Linux | Node job in `matter-bridge/`: `npm ci`, type check (with the matter.js bridge), build, and unit tests. |
| `i18n-catalogs` | `ubuntu-latest` | Runs `scripts/check-i18n-keys.ps1`. Each key in the web UI code must be in `en.js`, and each language must have the same keys and placeholders as English (see `docs/i18n.md`). Part of `ci-status`. |
| `platform-macros` | `ubuntu-latest` | Runs `scripts/check-os-macros.ps1`. Shared source files must not have OS preprocessor macros (see [platform-isolation.md](platform-isolation.md)). Part of `ci-status`. |
| `perf-baseline` | `ubuntu-latest` | Only for a push to `develop` that does not build. Copies the arm64 build of the earlier run as the performance baseline (see [Comparison with develop](#comparison-with-develop)). Never causes the run to fail. |
| `docker-verify` | `ubuntu-latest` | Builds the `ci` and `runtime` Docker targets, and runs the runtime image with `--version`. Makes sure that the image contains the Matter sidecar and the Home Assistant companion package (`blueprints/`, `packages/`, `dashboards/`, and `entity-manifest.json` in `share/aqualink-automate/web/homeassistant/`). An incorrect `.dockerignore` rule removed that package from the image in the past (see [docs/design/ha-companion-package.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/design/ha-companion-package.md)). |
| `ci-status` | `ubuntu-latest` | The **required** status check for all the jobs above, but not for `perf-baseline`. It always runs (`if: always()`). It fails if a job failed, was cancelled, or was skipped when the change needed it. A change to the documentation or a pull request from a fork can skip some jobs, and the check then still gives a result. |

**Changes to documentation only.** `build-and-test`, `e2e-ui`, `matter-bridge`, and `docker-verify` run only if `changes` gives `build == 'true'`. A change to the documentation thus skips them, and `ci-status` is successful. `branch-name`, `policy`, `commit-identity`, `zizmor`, `dependency-scan`, `i18n-catalogs`, and `platform-macros` always run, because they are quick.

**Modes of e2e-ui.** An environment variable selects the mode in `playwright.config.ts`. The three identity tests each run in a separate step with a new `--auth-state-dir`, because each one requires a different initial state. `auth.spec` needs no users, `admin.spec` creates an administrator, and `guest.spec` configures the Guest group.

| Run | Env set | Specs exercised |
|-----|---------|-----------------|
| default (without a login) | none | all the tests other than the identity tests |
| identity: first start and sessions | `AQUALINK_AUTH_MODE=enabled`, `npx playwright test e2e/auth.spec.ts` | first setup, sign-in and sign-out, sessions |
| identity: administration | `AQUALINK_AUTH_MODE=enabled`, `npx playwright test e2e/admin.spec.ts` | administration of users, groups, entitlements, and API keys |
| identity: guest and kiosk PIN | `AQUALINK_AUTH_MODE=enabled`, `npx playwright test e2e/guest.spec.ts` | access without a login, available controls, kiosk PIN |
| history enabled | `AQUALINK_HISTORY_DB` | recorded series and the chart |
| scheduler enabled | `AQUALINK_SCHEDULES_FILE` | create, change, and delete schedules |
| guided setup | `AQUALINK_SETUP=enabled` | start without a serial port, connection test, saved setup |

The other modes (TLS, bootstrap admin, open address, MQTT, and stored files) run in `automated-codescanning.yml`, which also runs all the modes above. See [automated-codescanning.yml](#automated-codescanningyml).

**Steps of docker-verify.**

1. Build the `ci` target, and then the `runtime` target (`aqualink-automate:verify`). After a download timeout, the job tries again.
2. Run `docker run --rm -e MATTER_ENABLED=false aqualink-automate:verify --version`.
3. Make sure that the sidecar is there (`node --version`, and the file `/opt/matter-bridge/dist/index.js`).

This job builds the full `Dockerfile` from source. The `docker-publish` job in a release does not do this, because it uses the installations that are already built. `docker-verify` is thus the only check of that build.

## _build.yml

`_build.yml` configures, builds, tests, and (optionally) packages the C++ project on each platform. It is a reusable workflow (`workflow_call`), and runs only when a different workflow starts it.

### Inputs

| Input | Type | Default | Used by |
|-------|------|---------|---------|
| `do_package` | boolean | `false` | Also make the packages with `cpack`, do a smoke test of each one, and upload them. `true` for a release. |
| `version_tag` | string | `""` | The `v*` tag for `DERIVED_VERSION_OVERRIDE` (see [Version stamping](#version-stamping)). Empty in CI. |
| `fetch_depth` | number | `1` | Checkout depth. CI uses `1`. A release uses `0`, because `git describe` and the check of the commit need the full history and the tags. |
| `upload_installtree` | boolean | `false` | On Linux, run `cmake --install` and upload the installation. `e2e-ui` and the release image use it, and do not compile again. `true` for CI and for a release. |

### The matrix

The matrix has four rows. With `fail-fast: false`, a failure on one platform does not cancel the others:

| Name | Compiler | Configure preset | Build preset | Test preset | Package preset |
|------|----------|------------------|--------------|-------------|----------------|
| Linux GCC | `gcc` | `config-linux-gcc` | `build-linux-gcc` | `test-linux-gcc` | `pack-linux-gcc` |
| Linux GCC (arm64) | `gcc` | `config-linux-gcc-arm64` | `build-linux-gcc-arm64` | `test-linux-gcc-arm64` | `pack-linux-gcc-arm64` |
| Windows MSVC | `msvc` | `config-windows-msvc` | `build-windows-msvc` | `test-windows-msvc` | `pack-windows-msvc` |
| macOS Clang | `llvm` | `config-macos-llvm` | `build-macos-llvm` | `test-macos-llvm` | `pack-macos-llvm` |

You can use the same presets locally (see [INSTALL.md](INSTALL.md)).

The arm64 row builds on an aarch64 runner, without a cross-compiler or QEMU. The packages thus have the correct architecture (`arm64` or `aarch64`) for a Raspberry Pi and other arm64 machines. The two Linux rows can upload their installation (`installtree-linux-gcc` and `installtree-linux-gcc-arm64`), if `upload_installtree` is `true`. CI uploads only the x64 one, for `e2e-ui`. A release uploads the two, and `docker-publish` makes the image from them.

`check-runners` selects the runner for the Linux x64 and Windows rows. The arm64 row uses `vars.RUNNER_LINUX_ARM`, or `ubuntu-26.04-arm` if there is no value. macOS always uses `macos-latest`. See [Self-hosted runners](#self-hosted-runners).

### Test scope

The `Test` step runs the full test preset **without an `-L` filter**. It thus runs the unit tests, the integration tests, and a smoke test of the benchmarks together.

### Benchmark results

In the smoke test, each benchmark operates for approximately 1 ms, to show that it works. The message-decoding benchmarks also make sure that they decode the correct messages. If they do not, the smoke test fails. In CI (but not for a release), the Linux arm64 row then runs all the benchmarks and measures the app. It uploads the results as `benchmark-results-linux-arm64`, and GitHub keeps them for 90 days:

| File | Contents |
|------|----------|
| `benchmarks.json` | Google Benchmark output for all benchmarks. |
| `application.json` | CPU time, maximum memory, and allocated (anonymous) memory of the app in three scenarios, with three samples each. |
| `comparison.md`, `comparison.json` | Only for pull requests into `develop`: the comparison below, and all its samples. |
| `environment.txt` | Commit, runner image, compiler path, kernel and CPU. |

`scripts/perf/measure_app.py` measures the app. It runs the real binary for some seconds for each sample. Two scenarios replay a recorded session (iAqualink and OneTouch) at ten times the bus speed. The third has a serial connection that sends no data, and shows primarily the cost of the main loop. To run the script with a Linux Release build:

```bash
python3 scripts/perf/measure_app.py --exe build/config-linux-gcc/src/aqualink-automate --out application.json
```

Only this row records times, because it has the same architecture as a Raspberry Pi. It runs on a GitHub-hosted machine if `RUNNER_LINUX_ARM` has no value. That machine is faster than a Pi. Use the values to compare builds, and not to calculate the speed on a Pi. These steps have `continue-on-error`, so they never cause the build to fail.

GitHub supplies more than one type of arm64 machine, and CPU figures can differ by 1.7 times between them. Do not compare figures from two runs unless `environment.txt` shows the same CPU. Use the comparison below, which runs both builds on one machine. The application runs without transparent huge pages, because they make its allocated memory change in 2 MiB steps.

### Comparison with develop

Each run that builds keeps its arm64 binaries and libraries. After the merge, the push to `develop` saves them as `perf-baseline-linux-arm64`, for 90 days (job `perf-baseline`). A pull request into `develop` downloads the newest one. `scripts/perf/compare_builds.py` then runs the builds one after the other on the same machine, five times. The result is a table in the job summary of the **Linux GCC (arm64)** job.

- The table has five benchmarks, and the CPU time and allocated memory of the app in the three scenarios. A lower value is better.
- **Clear change** has a value only if the change is a minimum of 2%, and if all the samples of one build are above all the samples of the other. Ignore all other differences.
- The baseline is the newest build of `develop`. It can be older or newer than the base of the pull request. The table shows the two commits. If the baseline comes from a pull request run, its commit is the last commit of that pull request.
- If there is no baseline, the summary tells you, and the job continues.
- A second table compares the pull request with an older build: the last full release (not a beta or a release candidate). If that release has no baseline, it is the oldest baseline. This table shows a slow rise that is too small to see in one pull request.

`scripts/perf/perf-budget.json` has the limits. **Over limit** shows a clear change that is a rise of at least the limit. Above the baseline of `develop`, GitHub shows a warning on the run. Above the older build, it shows a notice. The two never cause the build to fail. The limits are larger than the usual differences between two equal builds: approximately 1% for most benchmarks, 0.1% for memory, and up to 8% for replay CPU. The limit for idle CPU is in ms/s, because the idle value is very small and changes by more than 10% between equal builds.

The job `changes` runs the tests of the limits (`scripts/perf/test_compare_builds.py`).

To compare two local Linux Release builds, put each one in a directory, and then compare the two directories:

```bash
scripts/perf/stage_build.sh build/config-linux-gcc x64-linux-gcc /tmp/perf/old "$(git rev-parse HEAD)"
# change the code, build again, and use /tmp/perf/new
python3 scripts/perf/compare_builds.py --base /tmp/perf/old --head /tmp/perf/new --summary comparison.md --json comparison.json
```

### Packaging (release path only)

If `do_package` is `true`, the job does these steps:

1. **Make the packages.** On Linux, all the steps run **in a `gcc:15-bookworm` container** for each architecture. This container has glibc 2.36, the same as Debian Bookworm and Raspberry Pi OS. The packages thus operate on a Pi and on newer distributions. They include the libstdc++ and libgcc of GCC 15. The container does not use GCC 16, because no `gcc:16` image has glibc 2.36. On Windows and macOS, `cpack --preset=<package_preset>` runs on the host.
2. **Do a smoke test of the package on a clean system.** On Linux, this installs the `.deb` in a new `debian:bookworm` container. On Windows, it extracts the ZIP, and on macOS the TGZ. In each case, `aqualink-automate --version` must be successful. The Linux test uses `debian:bookworm` to find a missing dependency, or a glibc or libstdc++ that is too new.
3. **Upload the packages** as `packages-<configure_preset>` (for example `packages-config-linux-gcc`), with `retention-days: 30`.

### Version stamping

`_build.yml` sets the version with `-DDERIVED_VERSION_OVERRIDE=${{ inputs.version_tag || '0.0.0-dev' }}`. `cmake/GitVersionDerivation.cmake` uses this value before `git describe`. A build in CI without a tag thus has the version `0.0.0-dev`. The Docker image also gets its version in this way, because its build does not include `.git`. For a release, `version_tag` is the tag. A manual release thus has the correct version, although `github-release` creates the tag only at the end.

## release.yml

`release.yml` makes a release from a version tag or a manual start.

### Triggers

```yaml
on:
  push:
    tags: ["v*"]
  workflow_dispatch:
    inputs:
      version:     # e.g. v1.0.0, v1.0.0-beta.1
      prerelease:  # boolean
      dry_run:     # boolean — build packages but create no release
```

To start a release, push a `v*` tag, or start the workflow manually. The concurrency group is `release-<version>` with `cancel-in-progress: false`. A second run of the same version thus never cancels the first one.

### Job graph

```
resolve-version ──> approve ──> build-packages (_build.yml) ──> docker-publish ──┬─> homeassistant-addon-publish
                                                                                 └─> github-release ──> publish-repos (publish-repos.yml) ──> site
```

`promote-main` starts after `homeassistant-addon-publish` and `github-release`.

In a dry run (`is_dry_run == 'true'`), only `resolve-version` and `build-packages` run. The `cleanup-failed-prerelease` job always runs at the end (`if: always()`).

| Job | What it does |
|-----|--------------|
| `resolve-version` | Gets the version, and examines the tag and the conditions for a release (below). It also runs `scripts/sync-homeassistant-addon-version.ps1 -Check -Channel <c> -Version <v>`. The `config.yaml` version and the `CHANGELOG.md` of the Home Assistant add-on channel must agree with the tag. |
| `approve` | Waits until an owner approves the release (environment `release`). See [Approve the release](releasing.md#approve-the-release). |
| `build-packages` | Uses `_build.yml` with `do_package: true`, `upload_installtree: true`, `fetch_depth: 0`, and the `version_tag`. |
| `docker-publish` | Makes the `runtime` image for the two architectures from the installations, and pushes it. Then does a smoke test of the published image on each architecture. |
| `homeassistant-addon-publish` | Builds and pushes the Home Assistant add-on images (`homeassistant-amd64` and `homeassistant-aarch64`), which use the new app image. Adds the attestations. Then does a smoke test (bashio and `run.sh` must be there). |
| `github-release` | Pushes the tag for a manual start, downloads the packages, and creates the GitHub release. |
| `publish-repos` | Uses `publish-repos.yml` (with `contents: write` and `secrets: inherit`) to sign and publish the APT and DNF repositories. See [Release helpers](#release-helpers-suggest-versionyml-publish-reposyml). |
| `site` | Only for a tag event. Moves the branch `site` to the tag, which publishes the site for this release (see [Docs site](#docs-site-docsyml)). It also runs if `publish-repos` fails. |
| `promote-main` | Moves `main` forward to the released commit, for a prerelease too. Home Assistant reads the add-on from `main`. Thus, this job waits for the add-on images. |
| `cleanup-failed-prerelease` | If a **prerelease** fails after its tag exists, deletes the tag, so that you can use the same version again. It never deletes a stable tag, or a tag with a published release. It does nothing in a dry run. |

### resolve-version guards

`resolve-version` rejects an incorrect release before the builds start:

- **Format of the tag.** The tag must match `^v[0-9]+\.[0-9]+\.[0-9]+(-(alpha|beta|rc)\.[0-9]+)?$` (for example `v1.2.3` or `v1.2.3-rc.1`).
- **Commit in develop.** The commit must be in `origin/develop` (`git merge-base --is-ancestor`), and `origin/main` must be in its history. If not, `main` cannot move forward to it. This does not apply to a dry run, so you can test the workflow from all branches.
- **Existing tag.** For a manual start that is not a dry run, the job fails if the tag already exists.

### docker-publish

This job runs on Linux, but not in a dry run. It has `packages: write` for GHCR, and `id-token: write` and `attestations: write` for the attestations.

1. Sign in to GHCR. Sign in to Docker Hub only if `DOCKERHUB_USERNAME` has a value.
2. Get the tags from `docker/metadata-action`: `type=sha`, the full version, `major.minor`, `latest` (**only for a stable release**), and `edge` (**only for a prerelease**). See the table in [releasing.md](releasing.md).
3. Download the installations from `build-packages`. Then **make the image** (target `runtime-assembled`) for `linux/amd64` and `linux/arm64` (with QEMU), and push it. This does not compile C++ code again, only the TypeScript of the Matter sidecar. The step makes a maximum of 3 attempts. `--metadata-file` records the digest of the image.
4. **Add the attestations** for the digest: [build provenance](https://docs.github.com/actions/security-guides/using-artifact-attestations) (`actions/attest-build-provenance`) and an SPDX **SBOM** (`anchore/sbom-action` → `actions/attest-sbom`). With `push-to-registry: true`, they are in GHCR with the image. The digest identifies the exact image, and a tag does not.
5. Do a smoke test. Pull the image from GHCR for **each** architecture (arm64 with QEMU). `--version` must show the version of the release.

### github-release

This job does not run in a dry run. It has `contents: write` for the tag and the release, and `id-token: write` and `attestations: write` for the attestations.

1. For a manual start, push the tag to `origin`.
2. Download all the `packages-*` artifacts (`merge-multiple: true`).
3. **Sign the packages with GPG**, if `REPO_GPG_PRIVATE_KEY` has a value. This makes an `.asc` file for each package, a signed `SHA512SUMS` file, and the public key.
4. **Add the attestations:** build provenance and an SPDX SBOM for the packages. The SBOM is also a file of the release. To examine a package, use `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`.
5. Run `gh release create <tag> --generate-notes`, with `--prerelease` for a prerelease. Add the packages, signatures, checksums, and SBOM.

For the user procedure, see [SECURITY.md > Verifying build authenticity](SECURITY.md#verifying-build-authenticity). For the release procedure, see [docs/releasing.md](releasing.md).

## Release helpers (suggest-version.yml, publish-repos.yml)

These two workflows help with releases. None of them is a required check for a pull request.

### suggest-version.yml

This workflow runs for a pull request into `develop` from a `chore/release-*` branch, which prepares a release. It runs `scripts/next-version.sh --markdown` with the full history and the tags. The result is a comment on the pull request, and a job summary. The workflow **never creates a tag**. You select the version and push the tag (see the checklist in [releasing.md](releasing.md)). You can also run the script locally.

### publish-repos.yml

This workflow publishes the signed **APT** (reprepro) and **DNF** (createrepo_c) repositories to the `gh-pages` branch. `release.yml` uses it immediately after it creates the GitHub release. A `release: published` trigger is not possible, because GitHub does not start workflows for actions of the default `GITHUB_TOKEN`. To publish an existing release again, start the workflow manually with the `tag` input.

The job does these steps:

1. Download the `.deb` and `.rpm` files of the release.
2. Sign each `.rpm` (`rpm --addsign`), because the DNF repository uses `gpgcheck=1`.
3. Build the two repositories, and remove old versions.
4. Sign the repository metadata.
5. Publish the full content of the branch.

**Without the `REPO_GPG_PRIVATE_KEY` secret, the job does nothing.** For the setup, see [releasing.md](releasing.md).

The job runs on `ubuntu-latest`, so its tools change with the runner image. The image 26.04 has rpm 6.0.1, GnuPG 2.4.8, createrepo_c 1.2.1, and reprepro 5.3.x. The image 24.04 has rpm 4.18 and createrepo_c 0.17. These three rules keep the behaviour the same:

- **Use only the supported rpm macros to sign.** In `~/.rpmmacros`, these are `%_gpg_name`, `%_gpg_digest_algo`, `%_gpg_sign_cmd_extra_args` (`--batch --pinentry-mode loopback --passphrase-fd 3`), and a full path in `%__gpg`. **Never change `%__gpg_sign_cmd`.** Its format is different in rpm 4 and rpm 6. A value for one of them causes `gpg exec failed (2)` in the other. This error stopped the repository publication of v0.17.0-beta.2. `%__gpg` has the result of `command -v gpg`, because the default on 22.04 and 24.04 is `/usr/bin/gpg2`.
- **Use a temporary rpm database for `rpm --checksig`** (`--dbpath "$(mktemp -d)"`). rpm 6 uses `/var/lib/rpm` by default. That directory belongs to root, so `rpm --import` fails for the runner user. If a package has no signature, the result is only `digests OK`, and the job fails.
- **Use `createrepo_c` with `--general-compress-type gz`.** Version 1.0 and later uses zstd by default, and `yum` and older `zypper` clients cannot read it. Do not use `--compress-type`, because it applies only to comps and updateinfo.

**Old versions.** GitHub Pages has a limit of 1 GB, and each version adds approximately 54 MB. The job thus keeps the newest five versions (`KEEP_VERSIONS`). `cicd/repo/prune-packages.py` removes an older package only if the GitHub release of that version has the same package. If it does not, the package stays, and there is a warning. The job replaces the full content of the branch with its checkout (`keep_files: false`), because with `keep_files: true` the removed files come back. Thus, if the checkout fails, the job stops.

**Test without a release.** Do a **dry run** with the real runner and the real `gh-pages` branch: `gh workflow run publish-repos.yml -f tag=<an existing release tag> -f dry_run=true`. It does all the steps other than the last push, and the job summary shows "nothing was pushed". Do a dry run after a change of the runner image, and before a release. `release.yml` never sets `dry_run`.

To test only the signature step, use a container with the operating system of the runner (`docker run --rm -it ubuntu:26.04`). Install `rpm gnupg`, make a temporary key, write the same `~/.rpmmacros`, and run `rpm --addsign` for a local `.rpm`.

`docs.yml` also writes to the `gh-pages` branch. The package files (`apt/`, `rpm/`, `key.gpg`, and the `install-*.sh` scripts) belong to `publish-repos.yml`. All other pages redirect to the new site, and belong to the `redirects` job of `docs.yml`. The two workflows use the same concurrency group, `publish-repos`, because `publish-repos.yml` writes the full branch (see [Docs site](#docs-site-docsyml)).

## automated-codescanning.yml

Code scanning takes much time, because each scanner compiles the full project. It thus does not run on pull requests. It runs **each night** for `develop`, on the self-hosted runners that the repositories of the organisation share (see [ci-self-hosted-runners.md](ci-self-hosted-runners.md)). It finds problems, but it is not a condition for a merge. The build and the tests in `ci.yml` are that condition.

### Triggers

```yaml
on:
  schedule:
    - cron: '7 4 * * *'   # nightly, 04:07 UTC
  workflow_dispatch:
```

The time 04:07 UTC prevents a conflict with other workflows that start on the full hour, and with the `ac3forge` repository. That repository uses the same runners from 02:00 to 04:00 UTC. `develop` is the default branch, so each scan also updates the results in the Security tab. There is no scan of `main`, because `main` is always a commit of `develop`.

None of these jobs is a required status check.

### Branch matrix

Each job has the axis `strategy.matrix.branch: ['develop']`. To scan one more branch, for example a branch with corrections for an old release, add it to the list. For `schedule` and `workflow_dispatch`, `github.sha` and `github.ref` always refer to the **default branch**, and not to the branch that the job examines. Each job thus does these steps:

1. Check out `ref: ${{ matrix.branch }}`.
2. Get the commit immediately after that, in the step `Resolve checked-out SHA` (`git rev-parse HEAD`).
3. Give the branch and the commit to the tools that upload results. These are `ref` and `sha` for `codeql-action/upload-sarif` and `codeql-action/analyze`, and `-Dsonar.branch.name=${{ matrix.branch }}` for SonarCloud.

The artifacts (`e2e-coverage-xml`, `sarif-results`, and `sarif-file`) have the suffix `-${{ matrix.branch }}`, so that two branches do not use the same name.

### Jobs

| Job | Runs on | Scanner |
|-----|---------|---------|
| `CodeScanning_CodeQL` | Linux (**`big`**) | CodeQL (`c-cpp`). Does a full build, keeps only the results for `src/**`, and uploads them to the Security tab. It uses `linux_runner_big`, because GitHub-hosted runners stopped this job two times during the build (after 108 minutes, and after 2 h 33 min). There is only **one** large Linux runner. The job takes approximately 85 to 120 minutes. See [ci-self-hosted-runners.md](ci-self-hosted-runners.md). |
| `CodeScanning_CodeQL_JS` | Linux (GitHub-hosted) | CodeQL (`javascript-typescript`, `build-mode: none`) for the web UI (`assets/web/scripts`, `sw.js`) and the Matter sidecar (`matter-bridge/src`). There is no compilation, so it uses `ubuntu-latest`. `.github/codeql/codeql-config-js.yml` excludes third-party libraries and the `i18n/` data. |
| `CodeScanning_E2ECoverage` | Linux | Builds `aqualink-automate` with gcov (`config-linux-gcc-coverage`), and runs the Playwright tests in all modes (see below). `gcovr` then makes a coverage report (`coverage-e2e.xml`), which the job uploads as `e2e-coverage-xml-<branch>`. |
| `CodeScanning_SonarCloud` | Linux (**GitHub-hosted, pinned**) | SonarCloud with build-wrapper and a coverage build (`config-linux-gcc-coverage`, `-DUSE_SONARQUBE=ON`). Compiles the full project, makes the coverage report of the unit and integration tests, and downloads the end-to-end report. The scan uses the **two** reports (`sonar.coverageReportPaths`). SonarCloud shows `main` and `develop` as two branches. |
| `CodeScanning_MSVCCodeAnalysis` | Windows (**`big`**) | MSVC code analysis (`NativeRecommendedRules.ruleset`) of the `config-windows-msvc` build, with `scripts/run-msvc-code-analysis.ps1` (see [MSVC code analysis driver](#msvc-code-analysis-driver)). Uploads the SARIF file. It uses `windows_runner_big`. A run on 2026-12-05 took approximately 80 minutes, of which the analysis took 25 minutes (476 source files, 4 at the same time). There are **two** large Windows runners, so `main` and `develop` run at the same time. |

**Coverage from the two types of test.** The unit and integration tests do not run some code that only the full app uses (HTTP routes, WebSocket, MQTT, startup). `CodeScanning_E2ECoverage` runs the full app with the Playwright tests, and makes a second report. The app stops correctly after `SIGTERM` from Playwright (see `gracefulShutdown` in `playwright.config.ts`), so gcov can write its files. `CodeScanning_SonarCloud` waits for this job and uses the two reports. If the end-to-end job fails, the scan uses only the first report.

**Modes for coverage.** The job runs the modes of `e2e-ui` in [ci.yml](#ciyml), and the modes below. Each step has `continue-on-error`, because this job measures coverage, and `e2e-ui` is the functional test.

| Run | Env set | Code that it runs |
|-----|---------|-----------|
| TLS (https) | `AQUALINK_TLS=enabled` | the default tests with HTTPS: the TLS sessions of the server, and the automatic self-signed certificate |
| bootstrap admin | `AQUALINK_AUTH_MODE=enabled`, `AQUALINK_BOOTSTRAP_ADMIN=…`, `AQUALINK_BOOTSTRAP_ADMIN_PASSWORD=…`, `npx playwright test e2e/admin.spec.ts` | `--bootstrap-admin` at startup. `admin.spec` then signs in with that administrator |
| open address: warning | `AQUALINK_OPEN_BIND=warn` | address 0.0.0.0 without authentication: the warning at startup |
| open address: accepted | `AQUALINK_OPEN_BIND=ack` | the same, with `--insecure-no-auth` |
| MQTT (broker and Home Assistant discovery) | `AQUALINK_MQTT=enabled`, `npx playwright test e2e/mqtt.spec.ts` | the MQTT code (MqttClient, MqttIntegration, MqttHub, Home Assistant discovery). Playwright starts a local broker, and the app uses `--mqtt --home-assistant` |
| equipment cache in a file | `AQUALINK_EQUIPMENT_CACHE=<file>` | load and write the equipment cache |
| preferences in a file | `AQUALINK_PREFERENCES_FILE=<file>` | load and write the preferences |

### Failure reports

If a scheduled run fails, the job `report-failures` opens an issue with the label `nightly-analysis`. There is one issue for each scanner. If that issue is already open, the job adds a comment with a link to the new run. It uses the action `report-nightly-failure` from `icl-common-infra`. Close the issue after you correct the problem.

A failure is a job that did not complete, for example a build error. New results of a scan do not cause a job to fail, and are only in the Security tab or in SonarCloud. A manual run opens no issue. `fuzzing.yml` does the same for its weekly run, with the job `report-failure`.

GitHub runs scheduled workflows from the default branch, so a change to these jobs has an effect only after it is in `develop`.

### MSVC code analysis driver

`CodeScanning_MSVCCodeAnalysis` uses the script `scripts/run-msvc-code-analysis.ps1`. It does not use `microsoft/msvc-code-analysis-action`, because the last release of that action was in July 2023, and it uses an old Node version and commands that are deprecated.

1. The job builds the `config-windows-msvc` preset (Release). This makes `build/config-windows-msvc/compile_commands.json`.
2. The script reads that file, and ignores the source files in `deps`, `src/version`, and `test`. For each other file, it runs the same `cl.exe` command with `/analyze:only /analyze:quiet /analyze:log:format:sarif`, the ruleset, and a separate `/analyze:log`. This makes no object files, so the build does not change. The script removes the flags `/Fo`, `/Fd`, `/FS`, `/showIncludes`, `/WX`, and `/MP`. It changes the include directories in the ignored paths to `/external:I`, and excludes system headers. There are thus no results for third-party code.
3. The script makes one `results.sarif` file in the build directory, and removes duplicate results from headers. The `sarif` output has its path. The next two steps upload the file (`github/codeql-action/upload-sarif`, and the artifact `sarif-file-<branch>`).

If the analysis of one file fails (a compiler error, or a timeout of 30 minutes by default), the script fails. It thus never uploads an analysis that is not complete.

The script examines more than one file at the same time. The default number is `min(CPUs / 2, RAM-GB / 4)`, which is 4 on the `big` runner (8 vCPU, 24 GB). To change it, use `-Parallelism`.

**Use Windows PowerShell 5.1.** The step has `shell: powershell`, because the self-hosted Windows image does not include PowerShell 7. The script also operates with PowerShell 7. It needs the MSVC environment (`INCLUDE` and `LIB`) from the `setup-msvc-env` step. That step also runs on GitHub-hosted runners, because `run-cmake` loads the environment only for its own steps.

**Run the script locally.** Use a Visual Studio developer shell, after you build the Release preset (see [INSTALL.md](INSTALL.md)). `-Include` selects source files with wildcards, and `-Limit` sets the maximum number of files. A small selection takes only seconds:

```powershell
./scripts/run-msvc-code-analysis.ps1 -BuildDir build/config-windows-msvc `
    -IgnoredPaths deps, src/version, test `
    -Include 'src/jandy/devices/*' -OutputPath $env:TEMP/results.sarif
```

**Start the workflow from a branch.** The script comes from the branch of the *workflow*, and not from the branch that the job examines. The step `Fetch MSVC analysis driver (workflow ref)` checks out only the script at `github.sha` into `.msvc-analysis-tools/`. `-SourceRoot` refers to the code of `matrix.branch`. You can thus test a changed script on your branch with the code of `develop`. The composite actions in `.github/actions/` are different. They come from the examined branch, so a new one must first be in `main` and `develop`. A manual run also uploads its results for the examined branch, the same as the nightly run.

## Supply-chain scanning (trivy.yml, osv-scanner.yml, scorecard.yml)

These three workflows examine the supply chain, which `automated-codescanning.yml` does not. They run on `ubuntu-latest`, and do not build C++ code. The results are in **Security > Code scanning**. They never cause a pull request to fail.

| Workflow | Scanner | Covers | Triggers |
|----------|---------|--------|----------|
| `trivy.yml` | [Trivy](https://github.com/aquasecurity/trivy-action) | The runtime **container image**: Ubuntu packages, Node, and the `node_modules` of the Matter sidecar. Builds only the `runtime-base` stage. Reports HIGH and CRITICAL problems that have a correction. `runtime-base` runs `apt-get upgrade`, so the next build of the image usually corrects a problem in an Ubuntu package. | Pull request or push that changes `Dockerfile`, `matter-bridge/**`, and related files; each week; manual |
| `osv-scanner.yml` | [OSV-Scanner](https://github.com/google/osv-scanner-action) | The declared **dependencies**, compared with the OSV database. It reads the npm lockfiles and the **vcpkg C++ manifest** (`vcpkg.json`). No other scanner here reads the vcpkg manifest. Uses the reusable workflow of the OSV project. | Pull request or push that changes `vcpkg.json`, `**/package-lock.json`, and related files; each week; manual |
| `scorecard.yml` | [OpenSSF Scorecard](https://github.com/ossf/scorecard-action) | The **security settings of the repository**: pinned actions, branch protection, token permissions, dangerous workflows, and dependency tools. With `publish_results: true`, the public Scorecard badge shows the result. | `branch_protection_rule`; push to `develop`; each week; manual |

Each tool has a different function:

- **CodeQL, SonarCloud, and MSVC** examine our source code.
- **Dependabot** *updates* the Actions and npm dependencies, and gives alerts for their vulnerabilities.
- **OSV-Scanner** examines the vcpkg dependencies, which Dependabot cannot read. This includes the C++ libraries in the image, because Trivy finds no package data for them.
- **Trivy** examines the layers of the image.

`trivy.yml` and `osv-scanner.yml` run on pull requests, but not on pull requests from forks. `scorecard.yml` does not run on pull requests, because it needs a token that a fork does not have. The weekly runs start at 22:17, 22:27, and 22:37 UTC.

### Scorecard hardening applied

Two rules keep these Scorecard checks correct:

- **Token permissions.** Each workflow has `permissions: {}` at the top level. Only the job that needs it gets a `write` permission. Examples are `contents: write` for the jobs that create tags, `actions: write` for the cache job, and `security-events: write` for the SARIF jobs.
- **Pinned dependencies.** The external base images in the root `Dockerfile` (`ubuntu:26.04`, `node:26-bookworm-slim`) have an `@sha256:` digest. The `docker` entry in `.github/dependabot.yml` updates these digests each week. The `pip install` of the documentation build uses hashes (`scripts/requirements-docs.txt` with `--require-hashes`).

**One alert is expected, and we dismissed it in the Security tab.** The Dockerfiles of the Home Assistant add-on (`aqualink-automate/` and `aqualink-automate-edge/`) start with `FROM ghcr.io/iainchesworthlabs/aqualink-automate:${BUILD_VERSION}`. The Supervisor gets `BUILD_VERSION` from the `version` in `config.yaml`. That image exists only after `release.yml` publishes it, so the repository cannot contain its digest. Scorecard reports this as "containerImage not pinned by hash".

## Fuzzing (fuzzing.yml)

`fuzzing.yml` runs the libFuzzer harnesses for the parsers that read **data that is not trusted**. These are the RS-485 decoders (Jandy and Pentair), and the parsers for schedules, WebSocket JSON, MQTT payloads, configuration, query strings, JWTs, durations, and replay lines.

The workflow builds the `config-linux-llvm-fuzzing` preset (Clang with `-fsanitize=fuzzer,address`). It makes the initial data for each harness. For the decoders, this comes from the recorded files `test/fixtures/**/*.cap`. Then it runs each harness for a limited time. If a harness finds a crash, the job fails and uploads the input that caused it. The Scorecard **Fuzzing** check uses this workflow.

- **Triggers:** each week (`47 22 * * 1`), and pull requests that change a parser (`src/jandy/**`, `src/pentair/**`, and the related parts of `src/core/`) or the fuzz code (`fuzz/**`, `cmake/Fuzzing.cmake`). You can also start it manually with the `max_total_time` input. It is **not** a required check, but a crash is always a real bug.
- **Matrix:** one job for each of the ten harnesses, from `fuzz-jandy-message` to `fuzz-replay-line` (see [fuzzing.md](fuzzing.md)). The limits for forks are the same as for the build jobs.
- **Failure reports:** if the weekly run fails, the workflow opens a `nightly-analysis` issue, or adds a comment to the open one (see [Failure reports](#failure-reports)).
- **After a crash:** correct the decoder and add a regression test. Do not make the parser less strict. See [fuzzing.md](fuzzing.md).

## cache-prune.yml

This workflow keeps the Actions cache below its limit of 10 GB. It uses the `prune-actions-cache` action of `icl-common-infra`.

- **Triggers:** when a pull request closes, every six hours, and manually. The inputs are `dry-run`, and `purge` (deletes all the caches with this key prefix).
- **Function:** it deletes the caches of branches that no longer exist, and the older versions of each cache. It keeps the newest version, and each cache that a workflow used in the last 20 minutes.

## Dependabot auto-merge (dependabot-auto-merge.yml)

`.github/dependabot.yml` opens one pull request each week for each group (GitHub Actions, npm root, npm `matter-bridge/`, and Docker digests) into `develop`. A new release of a dependency must be seven days old (`cooldown`) before Dependabot suggests it.

`dependabot-auto-merge.yml` runs for each of these pull requests. If the update is not a major one, it enables GitHub **auto-merge**. GitHub then puts the pull request in the merge queue after **CI Status** passes.

- **This requires the secret `MERGE_QUEUE_TOKEN`.** It is a fine-grained personal access token with write access to Contents and Pull requests. Store it as a **Dependabot** secret of the organisation or the repository. GitHub does not put a pull request in the queue if the token of the workflow enabled auto-merge. Without the secret, the workflow does nothing.
- **Without the secret, combine these pull requests** in an integration branch with other changes. This also uses fewer CI runs.
- **You must merge major updates manually.** `dependabot/fetch-metadata` gives the *highest* type of update in a group. If a group contains a major update, the pull request stays open. A major update of a GitHub Action has its own pull request, so it does not stop the others. Updates of Docker digests have no version type, and merge automatically.
- The repository setting **Allow auto-merge** (Settings > General > Pull Requests) must be on.

## Attribution footers (strip-footers.yml)

Claude Code web sessions add an attribution footer to each pull request, issue, comment, and review that they save. The settings of the repository cannot prevent this. `strip-footers.yml` uses the workflow with the same name in [`icl-common-infra`](https://github.com/iainchesworthlabs/icl-common-infra), which removes the footer immediately after that.

- It removes only full lines of attribution. It does not change the same words in a sentence or in a code block. If a comment contains only a footer, it deletes the comment.
- GitHub runs the `issues` and `issue_comment` events only from the default branch. A change to these triggers thus applies only after it is in `develop`.
- It cannot change pull requests from a fork or from Dependabot, because the token is read-only there.
- It does not change commits. `.claude/settings.json` disables the attribution in commits and pull requests. For the rule, see [CONTRIBUTING.md](CONTRIBUTING.md#no-attribution-trailers).

## Docs site (docs.yml)

The site <https://iainchesworthlabs.com/aqualink-automate/> has the product pages (home, Support, Privacy) and the documentation. **Zensical** builds it from the Markdown in `docs/`. It reads `mkdocs.yml`, where `nav` selects the pages. The site is one of the product sites of [icl-site](https://github.com/iainchesworthlabs/icl-site), which has the bucket, the CloudFront distribution, the deploy roles, and the shared header, footer and stylesheet.

- **Pull requests** that change the site build it, check it, and publish a preview at `https://iainchesworthlabs.com/_preview/aqualink-automate/pr-<n>/`. The preview is deleted when the pull request closes. A pull request from a fork or from Dependabot gets no preview.
- **Production** is the branch `site`. A push to it builds the site and publishes it. Two workflows move the branch, with the App token of the release bot:
  - `release.yml` moves it to the tag of each release, betas included. This requires a tag event. A release that you start manually with `workflow_dispatch` does not move `site`.
  - `publish-site.yml` copies the files in `tools/docs/site_paths.json` from `develop` when they change. These are the product pages and the theme. The guides are not in the list, because a guide describes the behaviour of a release, and is published with it.
- **The `demo` job** builds the [browser demo](browser-demo.md) for a push to `site`, and the `build` job puts it at `demo/`. The build is long. If the push changes only the product pages, the job uses the demo from its cache.
- **The `guard` job** rejects a push to `site` that changes other files, unless the push moves the branch to a release.
- **Old address.** The documentation was at `https://iainchesworthlabs.github.io/aqualink-automate/`. After each deploy, the `redirects` job makes sure that the new site is available, and then replaces the old pages with redirects to the same path (`tools/docs/build_redirects.py`). The signed APT/DNF repositories stay at the old address, because each installed system has it in its package manager.
- **Checks.** `tools/docs/check_site.py` checks the links in the built HTML, the canonical addresses, and that no page loads a resource from another site. See [tools/docs/README.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/tools/docs/README.md).
- **Build.** `scripts/requirements-docs.txt` contains the Zensical version, all its dependencies, and their hashes (`pip install --require-hashes -r scripts/requirements-docs.txt`). A new version of Zensical can change the links, so update it manually:
    1. Change the version in `scripts/requirements-docs.in`.
    2. Make `requirements-docs.txt` again with the `uv pip compile … --generate-hashes` command in its header.
    3. Run `zensical build --strict` locally.

    With `--strict`, incorrect internal links and other warnings **cause the build to fail**. `theme.variant: classic` in `mkdocs.yml` keeps the appearance for which the theme (`overrides/`, `docs/stylesheets/aqualink.css`) is made.
- **Excluded pages.** `exclude_docs` in `mkdocs.yml` lists the pages that are not on the site, such as `design/`, `refactoring/`, and `alwin32/`. Zensical 0.0.60 ignored this list, so the step **Prune docs excluded from the published site** (`scripts/zensical-prune-excluded.py`) removes these pages. The current version (0.0.70) obeys the list, and the step reports `Pruned 0/N`. You can remove the step when no older version is necessary.
- **Links to files that are not on the site.** Relative links operate only between pages in `docs/` that are on the site. A link to an excluded page (for example `design/ha-companion-package.md`) or to a file outside `docs/` (for example `../docker-compose.yml`) causes the build to fail. For these, use a full `https://github.com/iainchesworthlabs/aqualink-automate/blob/main/…` URL.
- **No social preview cards.** Zensical does not support the `social` plugin yet.

### Set up the site

Do these steps one time. Without the secrets, the deploy job gives a warning and publishes nothing, and the old pages stay.

1. In icl-site, run `deploy-infra` after `aqualink-automate` is in `infra/lib/apps.ts`. This makes the deploy roles.
2. Set the OIDC subject claim of this repository to the keys `repo`, `context` and `event_name`:
   `gh api -X PUT repos/iainchesworthlabs/aqualink-automate/actions/oidc/customization/sub -F use_default=false -f 'include_claim_keys[]=repo' -f 'include_claim_keys[]=context' -f 'include_claim_keys[]=event_name'`
3. Set the repository secrets `DOCS_ROLE_ARN`, `DOCS_PREVIEW_ROLE_ARN`, `DOCS_BUCKET` and `DOCS_DISTRIBUTION_ID` from the outputs of the icl-site stack.
4. Create the branch `site` from `develop` to publish immediately. As an alternative, the next release creates it. The secrets `RELEASE_BOT_APP_ID` and `RELEASE_BOT_PRIVATE_KEY`, which the workflows use to move the branch, come from the organisation.
5. Add the ruleset `site-publish-only`, the same as in the other product repositories: only the release bot can create, move or delete the branch `site`. Do this after step 4, because the ruleset prevents it.
6. Run `site-deploy` in icl-site again, so that the tile on the company site links to the new pages.

## Browser demo (browser-demo.yml)

This workflow compiles the app to WebAssembly, assembles the [browser demo](browser-demo.md), and tests it with Playwright on a desktop and on a phone. The build is long. A pull request thus runs it only if it changes a part that is specific to the demo. A push to `develop` runs it for each change to the code or the web interface. If it fails there, correct the fault before the next release, because `docs.yml` does not publish the site without the demo.

You can download the result from the artifact `browser-demo`.

## Home Assistant add-on validation (homeassistant-addon.yml)

This workflow examines the Home Assistant add-on: `repository.yaml`, the stable `aqualink-automate/` folder, the generated `aqualink-automate-edge/` folder, and the Matter bridge add-on in `aqualink-matter-edge/` (see [homeassistant-addon.md](homeassistant-addon.md)). It runs for pushes to `develop`, and for pull requests, if the add-on or its scripts change.

The `validate` job does these checks:

1. **The YAML files are correct:** `repository.yaml`, `config.yaml` of the two channels, and all the translations.
2. **The Edge channel is generated.** The job runs `scripts/gen-homeassistant-edge-addon.ps1`, and fails if there is a difference. Do not edit the Edge folder manually.
3. **The translations agree with `config.yaml`.** Each language must have all the options (`configuration:`) and ports (`network:`), and no others.
4. **`run.sh` passes shellcheck.**
5. **The version is there.** `scripts/sync-homeassistant-addon-version.ps1 -Check` must be able to read `version:` in `config.yaml` of each channel. The Dockerfile gets the tag of its base image from this version (`BUILD_VERSION`), and there is no `build.yaml`. The comparison with the version of the *release* occurs in `release.yml` (`-Check -Channel <c> -Version <v>`).

The `homeassistant-addon-publish` job in `release.yml` publishes the add-on **images**.

## Home Assistant companion package validation (ha-companion.yml)

This workflow examines the blueprints, the helpers package, and the dashboard in `homeassistant/companion/` (see [homeassistant-companion.md](homeassistant-companion.md)). It runs for pushes to `develop`, and for pull requests, if these files, `scripts/check-ha-companion-entities.ps1`, or the workflow change.

The `validate` job does these checks:

1. **YAML check:** `yamllint` with the relaxed profile and no limit on the line length. Home Assistant YAML has special tags such as `!input`, and long Jinja lines.
2. **Entity names:** `scripts/check-ha-companion-entities.ps1` makes sure that each active `*.aqualink_automate_*` name is in `entity-manifest.json`. Entities with a panel label can be only in commented examples, or as blueprint inputs. The unit test `TestSuite_HaDiscovery_CompanionManifest` compares the manifest with `src/core/mqtt/ha_discovery.cpp`.
3. **Home Assistant check:** the job makes a temporary configuration with the helpers package, all the blueprints (through the `test-harness/` automations), and the `history_stats` examples. It then runs `hass --script check_config` in the official Home Assistant container. The step fails if the exit code is not zero, **or if the log has an ERROR line**. The second condition is necessary, because the exit code is 0 when a blueprint makes an incorrect automation.

`release.yml` publishes the companion **package** (`aqualink-automate-homeassistant-companion-<version>.zip`). See [releasing.md](releasing.md).

## Android wall panel (wall-panel.yml)

This workflow builds the [Android wall panel](wall-panel.md), runs its unit tests, and runs Android lint. The tests also make a picture of each screen, in the artifact `wall-panel-screens`. The workflow runs for pushes to `main` and `develop`, and for pull requests into them, if `android/wall-panel/`, `tools/wall-dashboard-trial/`, or the workflow change. It uses the JDK and the Android SDK of the `ubuntu-latest` image.

The artifact `wall-panel-debug` has the app package. Each run signs it with a new debug key, so uninstall the previous package before you install a new one. `release.yml` does not publish the app.

## Photo frame panel (photo-frame-panel.yml)

This workflow builds the SD card image of the [Arzopa wall panel](photo-frame-panel.md) from the source code: the boot loader, Linux, and a Debian system. It runs for pushes to `main` and `develop`, and for pull requests into them, if `panel/` or the workflow change. You can also start it by hand. The artifact `photo-frame-panel` is for tests only. Its key is new for each run, so a panel with this image accepts no upgrades.

In a release, the job `photo-frame-panel` of `release.yml` makes the files for users: `aqualink-automate-panel-p156w-<version>.img.xz` (the card), `.upd` (the signed upgrade), and `-packages.txt` (the version of each Debian package). It needs the secret `PANEL_SIGNING_KEY` and the public keys in `panel/keys/`. Without them, the release has no panel files. If this job fails, the release continues without them.

## Self-hosted runners

Most Linux and Windows jobs get their runner labels from the `check-runners` job (`_check-runners.yml`). This
job **examines** if a self-hosted runner is available at that time. macOS always uses `macos-latest`
(GitHub-hosted). The arm64 Linux row of `_build.yml` uses `RUNNER_LINUX_ARM`, because there is no self-hosted
arm64 runner.

`check-runners` has four outputs. `linux_runner` and `windows_runner` are for the shared runners.
`linux_runner_big` and `windows_runner_big` are for the runners with the `big` label (8 vCPU / 32 GB, 48 GB data
disks) in the `Labs CI Big Runners` group. Some jobs stopped on the shared runners, because the memory or the disk
was full. Only `CodeScanning_CodeQL (c-cpp)` and `CodeScanning_MSVCCodeAnalysis` use the large runners. If all the
large jobs use them, the total time is longer than with GitHub-hosted runners.

There is one large Linux runner, so two jobs for it run one after the other. There are two large Windows runners.
These numbers can change. To see the current runners, use `gh api orgs/<org>/actions/runners`.

For the full design, the rules for forks, and the known problems, see
[ci-self-hosted-runners.md](ci-self-hosted-runners.md).

### vcpkg disk hygiene

vcpkg keeps `deps/vcpkg/buildtrees` and `deps/vcpkg/packages` after it builds a port. The `Clean workspace` step in
`_build.yml` deletes `build` and `install`, but keeps `deps/vcpkg`. On a self-hosted runner, these directories thus
become larger (approximately 6.2 GB measured, of which OpenSSL has 1.0 GB). When the disk is full, the build fails:

```
ld.bfd: final link failed: No space left on device            # Linux, at [723/726]
fatal error C1085: Cannot write compiler generated file ...   # MSVC
  : No space left on device
```

On Linux, this occurred at the **link** step, after the compilation of all 726 files. It is thus a problem with the disk,
and not with the memory.

To prevent this, the `core` preset has:

```json
"VCPKG_INSTALL_OPTIONS": "--clean-buildtrees-after-build;--clean-packages-after-build"
```

**Set this only as a `cacheVariable` in the preset, and never as a `-D` argument.** `VCPKG_INSTALL_OPTIONS` is a CMake
*list*, with `;` between its items. `lukka/run-cmake` starts CMake through a shell, and the shell divides the command at
the `;`. The configure step then fails with `/bin/sh: --clean-packages-after-build: command not found` (exit code 127).
A `cacheVariable` does not go through a shell.

`scripts/check-vcpkg-cleanup.ps1` (CI job **vcpkg Disk Hygiene**, part of `CI Status`) examines three conditions. The
option must be in `core`, all presets must inherit `core`, and no workflow must use the option with `-D`.

**Old data.** The option prevents only *new* data. Each `Clean workspace` step on a self-hosted runner thus also runs:

```bash
rm -rf deps/vcpkg/buildtrees deps/vcpkg/packages
```

You can delete these two directories, because they contain only temporary data. The binary cache is in
`$HOME/.cache/vcpkg/archives`, so vcpkg does not build the ports again. The step does **not** delete `downloads/`. On a
self-hosted runner, that directory is in the cache with a size limit, and vcpkg would have to download the files again.

Each job cleans the runner on which it operates. **This does not include** runners that this repository never uses. The
supervisor in `iainchesworthlabs/ci-runners` could do that.

### Why SonarCloud is pinned to GitHub-hosted

`CodeScanning_SonarCloud` does **not** use `check-runners`. On the shared Linux runners, the scan step fails:

```
##[error]Action failed: ENOSPC: no space left on device, write
```

The cause is the **disk, and not the memory**. This comparison uses the same pull request (41 files) and the same
workflow on two runners:

| Runner | Result |
|---|---|
| `ubuntu-latest` | ✅ 77 minutes |
| `tf-gh-linux-runner-08` (shared) | ❌ 33 minutes, `ENOSPC` during the scan |

The run that failed **already had the cleanup** of the vcpkg directories. The steps on a shared runner with 12 GB of memory
were:

```
[success] Clean workspace (self-hosted)   <- the cleanup
[success] Configure
[success] Build with build-wrapper        <- completed, [724/725]
[failure] Run SonarCloud scan             <- ENOSPC
```

**More cleanup cannot correct this.** The cleanup is at the *start* of a job, but SonarCloud uses the most disk space at
the *end*. The output of build-wrapper, `compile_commands.json`, `.scannerwork`, and the analysis cache all come after
the cleanup. The data disk of a shared runner has 18 GB, and it also contains the ccache and vcpkg caches. A job thus has
less space than on a GitHub-hosted runner. We did not measure the exact use of the space.

**We do not use `linux_runner_big` for this job.** There is one such runner, and CodeQL uses it for approximately
100 minutes in each run. If SonarCloud waits for it, the Linux part of the code scanning increases from approximately 96 to
more than 140 minutes. SonarCloud operates correctly on a GitHub-hosted runner, and CodeQL does not.

**Limit of this result:** the largest change that we measured successfully has 41 files (77 minutes, GitHub-hosted). We did
not test a change with 71 files. If that fails, use `big`, and accept the longer time.

### Build parallelism on the shared Linux fleet

By default, Ninja uses `nproc + 2` jobs, and the presets do not change this. A runner with 8 vCPUs thus uses **-j10**. We
measured approximately **1.09 GiB** of memory for each compiler process (10 `cc1plus` processes with 10.9 GiB). A shared
Linux runner with 12 GB has **11.7 GiB available**, so only approximately 7% is free. The largest source files use more
than that, and the runner then stops during the build (`runner shutdown` / `exit 143`).

The runners do not all have the same memory. The overflow runners on AWS (`c5a.xlarge`) have 4 vCPUs and 8 GB, and a
limit of 6 jobs is too high for them. The Docker check stopped on them three times, with the message `The self-hosted runner
lost communication with the server` and no log. The third time, the limit was already 4 jobs, so the full cause is not
known. `docker-verify` thus always uses a GitHub runner with 16 GB.

The Linux builds thus get their limit from `scripts/ci-build-jobs.sh`. It allows 1.7 GiB for each job, up to 6 jobs: 4 jobs
with 8 GB, and 6 jobs with 12 GB or more. This applies to `_build.yml` (also for the packages in the container), `ci.yml`,
`release.yml`, `fuzzing.yml`, and the coverage builds in `automated-codescanning.yml`. It applies **only to CI**. On your
own machine, Ninja uses its default. On the other platforms, CI does not set a limit.

For `CodeScanning_CodeQL`, the number depends on the runner:

```yaml
--parallel ${{ contains(needs.check-runners.outputs.linux_runner_big, 'big') && '8' || '4' }}
```

If the large Linux runner is not available, `linux_runner_big` gives `ubuntu-latest`, which has 4 vCPUs and **16 GB**.
CodeQL increases the memory for each compiler process to approximately 2.2 GiB. With 8 processes, this is 17.6 GiB. The
large runner has 32 GB, but the GitHub-hosted runner does not have sufficient memory, and stopped the job two times (after
108 minutes, and after 2 h 33 min). With 4 processes, the build uses approximately 8.8 GiB.

`CodeScanning_MSVCCodeAnalysis` does not need this. Its *build* step uses the default of Ninja, which agrees with the
runner. Its *analysis* step calculates its own number (see
[MSVC code analysis driver](#msvc-code-analysis-driver)).

**The Docker build needs the limit as an argument.** The `cmake --build --preset build-linux-gcc` command in the
`Dockerfile` does not get the environment variables of the workflow. Without a limit, it used 10 processes, and the runner
with 12 GB stopped each time at the same file (`integration_test_scenarios.cpp`, 721/762). The `Dockerfile` thus has
`ARG CMAKE_BUILD_PARALLEL_LEVEL=""`. If it is empty, the build uses the default. Each step that builds the `ci` stage sets
this argument:

| Step | Target | Reason |
|---|---|---|
| `ci.yml` *Build CI target* | `ci` | the build that stopped |
| `ci.yml` *Build runtime target* | `runtime` | `COPY --from=ci`. **The value must be the same as above.** If it is not, Docker does not use the layer cache, and builds the `ci` stage again |
| `release.yml` *Docker Publish* | `runtime-assembled` | also `COPY --from=ci` |

The add-on build in `release.yml` uses a different Dockerfile without C++ code, so it does not need the argument.

**General rule: if you set `--parallel`, make sure that the value is correct for all the runners that the job can use.** If
you are not sure, do not set it. The default of Ninja agrees with the hardware.

### Repository variables

Set these in **Settings > Variables > Actions**.

| Variable | Values | Applies to |
|----------|--------|------------|
| `RUNNER_LINUX_MODE` | `auto` (default), `self-hosted`, `github-hosted` | All the Linux jobs with `check-runners` |
| `RUNNER_WINDOWS_MODE` | `auto` (default), `self-hosted`, `github-hosted` | All the Windows jobs with `check-runners` (`_build.yml`, MSVC code analysis) |
| `RUNNER_LINUX_ARM` | JSON array of labels, for example `["self-hosted","linux","arm64"]` | Only the arm64 Linux row of `_build.yml`. The default is the GitHub-hosted `ubuntu-26.04-arm` (free for public repositories). |

The two `_MODE` variables also apply to the `_big` outputs. If you set `github-hosted`, the CodeQL `c-cpp` job also uses a
GitHub-hosted runner, where it stopped during the build in the past.

The old variables `RUNNER_LINUX` and `RUNNER_WINDOWS` are not used for this selection now. `_check-runners.yml` contains the labels
(`self-hosted, Linux, X64, shared`, `self-hosted, Windows, X64, shared`, and the `big` labels). They must be the same as in
the `ci-runners` repository. The `shared` label prevents the use of a large runner for a usual job, because `runs-on`
accepts each runner that has all the given labels.

### Repository secret

`ORG_RUNNERS_TOKEN` (optional) is a token of the organisation `iainchesworthlabs` with the permission "Self-hosted runners:
read". With it, `check-runners` can see the runners of the organisation in
[iainchesworthlabs/ci-runners](https://github.com/iainchesworthlabs/ci-runners). Without it, the job sees only the runners
of this repository.

A job on a self-hosted runner has more steps than on a GitHub-hosted one. It cleans the workspace, uses the vcpkg cache in `~/.cache/vcpkg`, and (on Windows) loads the MSVC environment with `setup-msvc-env` from `icl-common-infra`.

### Provisioning

The images of the runners (Packer templates and scripts) are in
[iainchesworthlabs/ci-runners](https://github.com/iainchesworthlabs/ci-runners), and not in `cicd/` of this repository. All
the repositories of the organisation share them.

On the Linux image, large data does not go to the OS disk. The `data-root` of Docker and the `root` of containerd are on the `/data` disk. `~/.cache` and `~/.sonar` are links to `/data/cache`, which has a size limit. The image does not include `unattended-upgrades`, because it also had conflicts with `apt-get` in CI. After each job, the supervisor deletes old versions of the runner agent and the apt caches. For the details, see `cicd/packer/README.md` in that repository.

## Caching

### vcpkg binary cache

The `setup-vcpkg-cache` action restores the vcpkg binary cache. Its key depends on the operating system, and not on the job:

```text
vcpkg-${{ runner.os }}-<vcpkg-commit-hash>-<hashFiles(vcpkg.json, vcpkg-configuration.json, triplets, overlays)>
```

Jobs with the same triplet thus share one cache. For example, `build-and-test`, CodeQL, and SonarCloud all use `x64-linux-gcc`. The action still accepts the input `cache-key-prefix`, but it is **deprecated** and has no effect.

Self-hosted runners do not use `actions/cache`. They use the directory `~/.cache/vcpkg/archives` on their own disk (steps "Setup vcpkg cache (self-hosted)").

**`actions/cache` and vcpkg must use the same directory.** By default, `lukka/run-vcpkg` sets `VCPKG_DEFAULT_BINARY_CACHE` to its own directory. The cache is then always empty, and each run builds all the ports again. The action thus sets `binaryCachePath`, and the job fails if `VCPKG_DEFAULT_BINARY_CACHE` is a different directory. In a correct run, the log shows `Restored N package(s) from <home>/.cache/vcpkg/archives`, where N is tens or hundreds.

### Compiler cache (ccache)

The Docker builds use ccache, so a second attempt is faster. The self-hosted images also include it (5 GB, compressed). The CMake builds in `_build.yml` use only the vcpkg binary cache.

### setup-cpp-toolchain behavior

The action installs only the tools that each platform needs:

- **Linux:** CMake and Ninja with `aminya/setup-cpp`, and GCC with `setup-gcc` from `icl-common-infra`. If the input is `llvm`, `setup-llvm` also installs Clang.
- **Windows:** CMake and Ninja. The runner image already includes MSVC.
- **macOS:** `brew install llvm cmake ninja`. The action puts the `llvm` of Homebrew first on the `PATH`.

This action does not run on self-hosted runners, because their image already includes the tools.

`.github/toolchain-versions.json` sets the versions: GCC 16, Clang 23, and a minimum MSVC toolset of 14.51. The `setup-msvc-env` action fails if the toolset is older. The Dockerfile has its own `GCC_VERSION`. Keep the two the same.
