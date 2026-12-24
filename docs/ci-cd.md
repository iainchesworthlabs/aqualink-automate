# CI/CD pipelines and self-hosted runners

*For maintainers operating the GitHub Actions pipelines. This is the source of truth for the workflow set, their triggers and jobs, the reusable build workflow, and self-hosted runner configuration. The release process these pipelines run is described in [docs/releasing.md](releasing.md); the branch and PR rules that drive CI triggers are in [CONTRIBUTING.md](CONTRIBUTING.md).*

## Workflow set

The table below is the complete inventory of everything under `.github/` — the core build/test/release pipeline, the scanners, and the self-contained supporting workflows, plus the repo's composite actions. Every workflow has a section below.

| File | Kind | Purpose |
|------|------|---------|
| `.github/workflows/ci.yml` | Workflow | Build, test, e2e, and Docker verification on every push and PR. |
| `.github/workflows/_build.yml` | Reusable workflow (`workflow_call`) | The shared configure/build/test/package matrix. Called by both `ci.yml` and `release.yml`. |
| `.github/workflows/_check-runners.yml` | Reusable workflow (`workflow_call`) | Live self-hosted-runner-availability check shared by `_build.yml`, `ci.yml`, `release.yml`, `fuzzing.yml`, and `automated-codescanning.yml`. See [Self-hosted runners](#self-hosted-runners) and [ci-self-hosted-runners.md](ci-self-hosted-runners.md). |
| `.github/workflows/release.yml` | Workflow | Build packages, publish the Docker + Home Assistant add-on images, create the GitHub release, and publish the APT/DNF repos for a `v*` tag. |
| `.github/workflows/publish-repos.yml` | Reusable workflow (`workflow_call`) + dispatch | Publish the GPG-signed APT/DNF package repos to `gh-pages`. Called by `release.yml` after the release is created; dispatchable to (re)publish a tag. |
| `.github/workflows/auto-tag.yml` | Workflow | Opt-in (repo variable `AUTO_TAG_ENABLED`): advances the prerelease counter tag on a code push to `main`, firing `release.yml`. Off by default — tags are pushed by hand. |
| `.github/workflows/suggest-version.yml` | Workflow | Advisory next-version suggestion on the `develop` → `main` release PR (sticky comment). Never creates a tag. |
| `.github/workflows/automated-codescanning.yml` | Workflow | CodeQL (C/C++ and JavaScript/TypeScript), SonarCloud, and MSVC static analysis, nightly against `main` and `develop` (not on PRs). |
| `.github/workflows/cache-prune.yml` | Workflow | Delete the Actions caches that nothing can restore. |
| `.github/workflows/trivy.yml` | Workflow | Trivy scan of the runtime container image (OS packages + Node deps) → Security tab. |
| `.github/workflows/osv-scanner.yml` | Workflow | OSV-Scanner CVE check of declared dependencies, incl. the vcpkg C++ manifest → Security tab. |
| `.github/workflows/scorecard.yml` | Workflow | OpenSSF Scorecard supply-chain posture grade → Security tab. |
| `.github/workflows/fuzzing.yml` | Workflow | Bounded libFuzzer run over the untrusted-input parsers (RS-485 decoders plus the JSON/config/web/auth inputs) on a weekly cron + parser-touching PRs. Feeds Scorecard's Fuzzing check. See [fuzzing.md](fuzzing.md). |
| `.github/workflows/dependabot-auto-merge.yml` | Workflow | Flags non-major Dependabot PRs for GitHub auto-merge; they land on `develop` once the required checks pass. |
| `.github/workflows/strip-footers.yml` | Workflow | Removes tool attribution footers from pull request bodies, issues, comments and reviews. |
| `.github/workflows/docs.yml` | Workflow | Build and check the site on pull requests that change it, with a preview. A push to the branch `site` publishes it to `https://iainchesworthlabs.com/aqualink-automate/`. See [Docs site](#docs-site-docsyml). |
| `.github/workflows/publish-site.yml` | Workflow | Copy a change to the product pages from `develop` to the branch `site`, so that it goes live between releases. |
| `.github/workflows/homeassistant-addon.yml` | Workflow | Validate the Home Assistant add-on wrapper (YAML, shellcheck, translation coverage, generated-Edge-channel drift, version lock-step) on add-on-touching pushes and PRs. |
| `.github/workflows/ha-companion.yml` | Workflow | Validate the Home Assistant companion package (`homeassistant/companion/`): yamllint, entity references vs `entity-manifest.json`, and blueprint/package schema via `check_config` in the official Home Assistant container. |
| `.github/actions/setup-cpp-toolchain` | Composite action | Install the platform-appropriate compiler and build tools. |
| `.github/actions/setup-vcpkg-cache` | Composite action | Configure and restore the OS-keyed vcpkg binary cache. |
| `.github/actions/setup-msvc-env` | Composite action | Load the MSVC environment on self-hosted Windows runners, and on any runner for the MSVC code analysis job (sources `vcvars64.bat`, exports the env delta to `$GITHUB_ENV`). |
| `scripts/run-msvc-code-analysis.ps1` | Script (nightly `CodeScanning_MSVCCodeAnalysis` job) | Runs MSVC C++ Code Analysis (`cl.exe /analyze`) over every translation unit in the Release build's `compile_commands.json` and merges the per-file SARIF into one file; first-party replacement for `microsoft/msvc-code-analysis-action`. See [MSVC code analysis driver](#msvc-code-analysis-driver). |
| `scripts/check-vcpkg-cleanup.ps1` | Guard-rail script (CI job *vcpkg Disk Hygiene*) | Fails if `VCPKG_INSTALL_OPTIONS` is missing from the `core` preset, if a concrete preset stops inheriting `core`, or if a workflow re-introduces the option as a `-D` argument. See [vcpkg disk hygiene](#vcpkg-disk-hygiene). |
| `.github/actions/ensure-gcovr` | Composite action | Put `gcovr` on `PATH`, installing it only if the runner image lacks it. Must run **before** any coverage-preset CMake configure: `ENABLE_COVERAGE` makes `test/CMakeLists.txt` call `setup_target_for_coverage_gcovr_*`, and `CodeCoverage.cmake` raises `FATAL_ERROR "gcovr not found!"` at *configure* time, not at report time. |

`ci.yml` and `release.yml` share one build definition (`_build.yml`), so the suites that run on a PR and the suites that gate a release can never drift.

### Shared infrastructure (icl-common-infra)

Some jobs call reusable workflows and actions of [icl-common-infra](https://github.com/iainchesworthlabs/icl-common-infra), the infrastructure all the labs' repositories share. Each `uses:` line is pinned to a commit, with the tag in a comment. To move every pin to a new tag, check that tag out and run:

```bash
python3 tools/ci/repin.py --infra ../icl-common-infra --version v0.1.N
```

What this repository uses, and what it does not use yet, is in [docs/design/icl-template-adoption.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/design/icl-template-adoption.md).

## ci.yml

`ci.yml` builds on push only for the long-lived branches (`main`, `develop`); every other branch is exercised through its pull request into `develop` or `main`.

### Triggers

```yaml
on:
  push:
    branches: ["main", "develop"]
  pull_request:
    branches: ["develop", "main"]
```

Only `main` and `develop` build on push. Feature branches build via their `pull_request` into `develop`/`main` (the `pull_request` trigger targets those two branches). A WIP push to a branch that has no open PR runs no CI at all — and a push to a branch that *does* have a PR is already covered by the PR run, so this also avoids the push+PR double-run.

Concurrency is keyed on the PR head branch (or the ref for branch pushes) with `cancel-in-progress: true`, so a new push supersedes an in-flight run for the same PR or branch.

### Jobs

| Job | Runs on | What it does |
|-----|---------|--------------|
| `changes` | `ubuntu-latest` | Classifies the change via the GitHub API: `docs/**`, `overrides/**`, `tools/docs/**`, `mkdocs.yml`, `docs.yml`, `publish-site.yml`, `LICENSE`, and `*.md` never affect the binary. The heavy jobs below run only when it reports `code == 'true'`; anything not clearly docs counts as code. |
| `branch-name` | `ubuntu-latest` | PR only. Checks that the head branch is `<type>/<name>` with an allowed commit type. `develop`, `main` and `dependabot/**` heads are accepted (see [CONTRIBUTING.md](CONTRIBUTING.md#branch-naming)). A **required** status check on `develop`/`main`. |
| `policy` | `ubuntu-24.04` | PRs into `develop` only. Static checks from `icl-common-infra`: branch name, commit and pull request text, pinned actions, and the changelog fragment. It reads the pull request body from the API, so after an edit of the body, re-run the job. Not run on the `develop` -> `main` promotion, whose commits were checked on their way into `develop`. |
| `zizmor` | `ubuntu-24.04` | Security analysis of the workflows and composite actions. Fails on findings of medium severity and above. |
| `dependency-scan` | `ubuntu-latest` | PR only. Fails when the change adds a dependency with a known vulnerability of moderate severity or above. |
| `build-and-test` | Per-OS matrix (see [_build.yml](#_buildyml)) | Calls `_build.yml` with no packaging. Configures, builds, and runs the full test suite on Linux, Windows, and macOS. |
| `e2e-ui` | Linux | Downloads the install tree uploaded by `build-and-test` (no recompile), then runs the Playwright UI suite once per mode (see the mode table below). |
| `matter-bridge` | Linux | Node job in `matter-bridge/`: `npm ci`, typecheck (including the matter.js bridge), build, and unit tests. |
| `i18n-catalogs` | `ubuntu-latest` | Runs `scripts/check-i18n-keys.ps1`: every key referenced in web-UI code exists in `en.js`, and every shipped locale catalog has exact key + placeholder parity with English (see `docs/i18n.md`). Part of the `ci-status` aggregate. |
| `platform-macros` | `ubuntu-latest` | Runs `scripts/check-os-macros.ps1`: no OS preprocessor macro may gate shared, non-platform source (see [platform-isolation.md](platform-isolation.md)). Part of the `ci-status` aggregate. |
| `version-check` | `ubuntu-latest` | PR-into-`main` only. Compares what `git describe` resolves on the PR head versus the base. **Blocking at the job level** — when the resolved version is unchanged it emits `::error::` and `exit 1`, failing the job. It is, however, intentionally excluded from the `ci-status` aggregator's `needs` list, so a failed `version-check` does not by itself fail the aggregated `ci-status` required check. |
| `docker-verify` | Linux | Builds the `ci` and `runtime` Docker targets, smoke-tests the runtime image with `--version`, asserts the Matter sidecar is bundled, and asserts the HA companion package (`blueprints/`, `packages/`, `dashboards/`, `entity-manifest.json` under `share/aqualink-automate/web/homeassistant/`) is present and non-empty — a regression guard for the class of bug where a stale `.dockerignore` rule silently dropped that content from the image (see [docs/design/ha-companion-package.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/design/ha-companion-package.md)). |
| `ci-status` | `ubuntu-latest` | The aggregated **required** status check (alongside `branch-name`). Runs `if: always()` over every job above except `branch-name` and `version-check`. It fails when one of them failed or was cancelled, or was skipped although this change needed it. Jobs that a docs-only change or a fork PR does not run may be skipped, so a required check is never left pending. |

**Docs-only gating.** `build-and-test`, `e2e-ui`, `matter-bridge`, `version-check`, and `docker-verify` are all gated on `changes` reporting `code == 'true'`, so a docs-only change skips the whole build/test matrix while `ci-status` still reports success. `branch-name`, `policy`, `zizmor`, `dependency-scan`, `i18n-catalogs`, and `platform-macros` run regardless (cheap, source-only checks).

**e2e-ui modes.** The Playwright runs mirror the modes encoded in `playwright.config.ts`, selected by environment variable. The three identity specs each run in their own step because they have incompatible auth-store preconditions (auth.spec needs an empty store for the first-run wizard; admin.spec self-seeds an admin; guest.spec configures the Guest scope), so each must boot against a fresh `--auth-state-dir`:

| Run | Env set | Specs exercised |
|-----|---------|-----------------|
| default (unauthenticated) | none | every spec except the identity ones |
| identity — first-run + sessions | `AQUALINK_AUTH_MODE=enabled`, `npx playwright test e2e/auth.spec.ts` | setup wizard, login/logout, session management |
| identity — admin management | `AQUALINK_AUTH_MODE=enabled`, `npx playwright test e2e/admin.spec.ts` | users/groups/entitlements/API-key admin UI |
| identity — guest mode + kiosk PIN | `AQUALINK_AUTH_MODE=enabled`, `npx playwright test e2e/guest.spec.ts` | anonymous guest browsing, affordance gating, kiosk PIN |
| history enabled | `AQUALINK_HISTORY_DB` | recorded series + chart |
| scheduler enabled | `AQUALINK_SCHEDULES_FILE` | schedule CRUD |
| guided setup | `AQUALINK_SETUP=enabled` | start without a serial port, connection test, saved setup |

The remaining modes (TLS, bootstrap admin, open bind, MQTT, and the persistence modes) run in `automated-codescanning.yml`'s coverage sweep, which is a superset of this table — see [automated-codescanning.yml](#automated-codescanningyml).

**docker-verify checks.** It builds the `ci` target, then the `runtime` target (tagged `aqualink-automate:verify`), runs `docker run --rm -e MATTER_ENABLED=false aqualink-automate:verify --version`, and confirms the bundled sidecar is present (`node --version` plus a test for `/opt/matter-bridge/dist/index.js`). Both Docker builds are wrapped in a bounded retry so a transient Docker Hub base-image timeout does not fail CI. This cold, from-source build is kept deliberately as the gate that the multi-stage `Dockerfile` + vcpkg toolchain still build end to end — the release path's `docker-publish` assembles its image from prebuilt install trees and skips this, so `docker-verify` is its safety net.

## _build.yml

`_build.yml` is the single definition of how the C++ project is configured, built, tested, and optionally packaged on each platform. It is a `workflow_call` reusable workflow — it has no triggers of its own and only runs when another workflow calls it.

### Inputs

| Input | Type | Default | Used by |
|-------|------|---------|---------|
| `do_package` | boolean | `false` | Also run `cpack`, the per-OS install/extract smoke test, and the package artifact upload. The release path sets this `true`. |
| `version_tag` | string | `""` | The resolved `v*` tag, threaded into configure as `DERIVED_VERSION_OVERRIDE` so the build stamps it deterministically (see below). Empty in CI. |
| `fetch_depth` | number | `1` | Checkout depth. CI uses `1`; releases pass `0` so `git describe` and the cut-from-main check see full history and tags. |
| `upload_installtree` | boolean | `false` | On Linux, run `cmake --install` and upload the relocatable FHS install tree(s) that `e2e-ui` and the assembled release image consume instead of recompiling. Both CI and the release path set this `true`. |

### The matrix

The job runs a four-row matrix with `fail-fast: false`, so one platform failing does not cancel the others:

| Name | Compiler | Configure preset | Build preset | Test preset | Package preset |
|------|----------|------------------|--------------|-------------|----------------|
| Linux GCC | `gcc-15` | `config-linux-gcc` | `build-linux-gcc` | `test-linux-gcc` | `pack-linux-gcc` |
| Linux GCC (arm64) | `gcc-15` | `config-linux-gcc-arm64` | `build-linux-gcc-arm64` | `test-linux-gcc-arm64` | `pack-linux-gcc-arm64` |
| Windows MSVC | `msvc` | `config-windows-msvc` | `build-windows-msvc` | `test-windows-msvc` | `pack-windows-msvc` |
| macOS Clang | `llvm` | `config-macos-llvm` | `build-macos-llvm` | `test-macos-llvm` | `pack-macos-llvm` |

These are the same presets you use locally — see [INSTALL.md](INSTALL.md).

The arm64 row builds **natively** on an aarch64 runner (no cross-compile / QEMU) so the `.deb`/`.rpm`/`.tgz` install on a Raspberry Pi and other arm64 hosts; CPack derives the package architecture from the target, so the packages are correctly labelled `arm64`/`aarch64`. Both Linux rows can upload their install tree (`installtree-linux-gcc` / `installtree-linux-gcc-arm64`, gated on the `upload_installtree` input): CI uploads only the x64 tree (for `e2e-ui`), while the release path uploads both so `docker-publish` can assemble the multi-arch image without recompiling.

Runner selection per row is `vars.RUNNER_LINUX` / `vars.RUNNER_LINUX_ARM` / `vars.RUNNER_WINDOWS` with a GitHub-hosted fallback (the arm64 row falls back to `ubuntu-24.04-arm`); macOS always runs on `macos-latest`. See [Self-hosted runners](#self-hosted-runners).

### Test scope

The `Test` step runs the full test preset with **no `-L` label filter**, so the unit tests, the integration tests and a benchmark smoke run execute in one pass. There is no separate fast/slow split in CI.

### Benchmark results

The smoke run gives each benchmark about 1 ms, to prove that it works. The message-decoding benchmarks also check that they decode what they claim to time, and the smoke run fails when they do not. On CI builds (not releases), the Linux arm64 row then runs the full suite, measures the application, and uploads the `benchmark-results-linux-arm64` artifact, kept for 90 days:

| File | Contents |
|------|----------|
| `benchmarks.json` | Google Benchmark JSON output for every benchmark. |
| `application.json` | CPU time, peak memory and allocated (anonymous) memory of the application in three scenarios, three samples each. |
| `comparison.md`, `comparison.json` | Pull requests into `develop` only: the comparison below, and every sample behind it. |
| `environment.txt` | Commit, runner image, compiler path, kernel and CPU. |

`scripts/perf/measure_app.py` makes the application figures. It runs the real binary for a few seconds per sample: twice as a replay of a recorded session (iAqualink and OneTouch) at ten times bus speed, and once with a serial connection that never sends a byte. The idle figure is mostly the cost of the main loop. To run it on a Linux Release build:

```bash
python3 scripts/perf/measure_app.py --exe build/config-linux-gcc/src/aqualink-automate --out application.json
```

Only this row records timings, because it has the same architecture as a Raspberry Pi and, unless `RUNNER_LINUX_ARM` is set, runs on a GitHub-hosted machine. The hosted machine is faster than a Pi, so use the figures to compare builds, not to predict speed on a Pi. The steps are `continue-on-error`: they report and never fail the build.

### Comparison with develop

A push to `develop` saves its arm64 binaries and their libraries as the `perf-baseline-linux-arm64` artifact, kept for 90 days. A pull request into `develop` downloads the newest one, and `scripts/perf/compare_builds.py` runs the old and the new build alternately on the same machine, for five rounds. The table is in the job summary of the **Linux GCC (arm64)** job.

- The table has five benchmarks, and the CPU time and allocated memory of the application in the three scenarios. Lower is better.
- **Clear change** is filled in only when the change is at least 2% and every sample of one build is above every sample of the other. Treat any other difference as noise.
- The baseline is the newest `develop` build, which can be older or newer than the commit the pull request started from. The table names both commits.
- If there is no baseline, the summary says so and the job continues.

To compare two local Linux Release builds, stage each one, then compare the two directories:

```bash
scripts/perf/stage_build.sh build/config-linux-gcc x64-linux-gcc /tmp/perf/old "$(git rev-parse HEAD)"
# change the code, build again, and stage into /tmp/perf/new
python3 scripts/perf/compare_builds.py --base /tmp/perf/old --head /tmp/perf/new --summary comparison.md --json comparison.json
```

### Packaging (release path only)

When `do_package` is `true`:

1. On Linux, the whole configure/build/test/`cpack` sequence for the release path runs **inside a `gcc:15-bookworm` container** (glibc 2.36 — the Debian Bookworm / Raspberry Pi OS baseline), natively per arch, so the produced packages run on a stock Pi and every newer distro; the bundled gcc-15 libstdc++/libgcc keep the older-glibc base safe for the C++23 code. Windows and macOS run `cpack --preset=<package_preset>` on the host after the normal build.
2. Smoke-tests the package on a clean target — installs the `.deb` in a fresh `debian:bookworm` container (Linux), extracts the ZIP and runs the exe (Windows), or extracts the TGZ and runs the binary (macOS). Each asserts `aqualink-automate --version` succeeds. The Linux test deliberately uses a clean `debian:bookworm` rather than the build image: it catches both a missing runtime dependency and a regression to a too-new glibc/libstdc++ baseline (which a newer-distro test would silently pass) before the package is published.
3. Uploads the packages as an artifact named `packages-<configure_preset>` (for example `packages-config-linux-gcc`), with `retention-days: 30`.

### Version stamping

The version is threaded explicitly into the configure step: `_build.yml` passes `-DDERIVED_VERSION_OVERRIDE=${{ inputs.version_tag || '0.0.0-dev' }}` (so a CI build with no tag stamps `0.0.0-dev` rather than emitting a noisy `git describe` warning on the shallow checkout), and `cmake/GitVersionDerivation.cmake` honors `DERIVED_VERSION_OVERRIDE` over `git describe` (it is also how the Docker image is versioned, since the build context omits `.git`). Release callers pass the resolved tag as `version_tag`, so a `workflow_dispatch` build stamps the right version even though its tag does not exist yet (`github-release` pushes it at the very end) — no local pre-tagging is needed.

## release.yml

`release.yml` produces a release from a version tag or a manual dispatch.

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

There is **no `push` to `main` trigger** — pushing to `main` does not release. A release is cut either by pushing a `v*` tag or by running the workflow manually. Concurrency is grouped on `release-<version>` with `cancel-in-progress: false`, so an in-flight release is never cancelled by a second run of the same version.

### Job graph

```
resolve-version ──> build-packages (_build.yml) ──> docker-publish ──┬─> homeassistant-addon-publish
                                                                     └─> github-release ──> publish-repos (publish-repos.yml) ──> site
```

Every job after `build-packages` is skipped on a dry run (`is_dry_run == 'true'`); `build-packages` still runs so the pipeline can be validated end to end without publishing. A `cleanup-failed-prerelease` job additionally watches the graph with `if: always()` (below).

| Job | What it does |
|-----|--------------|
| `resolve-version` | Resolves the version from the trigger, validates the tag, and enforces the release guards (below). Also re-runs the Home Assistant add-on version lock-step check (`scripts/sync-homeassistant-addon-version.ps1 -Check -Channel <c> -Version <v>`), which requires both that channel's `config.yaml` version AND its `CHANGELOG.md` to match the release tag — so a release cannot ship a drifted add-on version or a missing changelog entry. |
| `build-packages` | Calls `_build.yml` with `do_package: true`, `upload_installtree: true`, `fetch_depth: 0`, and the resolved `version_tag`. |
| `docker-publish` | Assembles and pushes the multi-arch `runtime` image from the prebuilt install trees, then smoke-tests the published image on both architectures. |
| `homeassistant-addon-publish` | Builds and pushes the per-arch Home Assistant add-on wrapper images (`homeassistant-amd64` / `homeassistant-aarch64`) on top of the just-published app image, attests them, and smoke-tests the pulled wrapper (bashio + `run.sh` present). |
| `github-release` | Pushes the tag for dispatch builds, downloads the package artifacts, and creates the GitHub release. |
| `publish-repos` | Calls `publish-repos.yml` (with `contents: write` and `secrets: inherit`) to sign and publish the APT/DNF repos from the just-created release — see [Release helpers](#release-helpers-auto-tagyml-suggest-versionyml-publish-reposyml). |
| `site` | On a tag event only, moves the branch `site` to the tag, which publishes the site for this release — see [Docs site](#docs-site-docsyml). A failure of `publish-repos` does not stop it. |
| `cleanup-failed-prerelease` | If a non-dry-run **prerelease** fails after its tag exists, deletes the orphaned tag — never a stable tag, and never one that already has a published release — so the same version can be re-tagged cleanly. |

### resolve-version guards

`resolve-version` rejects a bad release before any package is built:

- **Tag format.** The tag must match `^v[0-9]+\.[0-9]+\.[0-9]+(-(alpha|beta|rc)\.[0-9]+)?$` (for example `v1.2.3` or `v1.2.3-rc.1`).
- **Cut from main.** Real releases must be contained in `origin/main` (`git merge-base --is-ancestor` against the fetched `origin/main`). `develop` is the integration branch; only `main` holds released code. Dry runs are exempt so the pipeline can be validated from any branch.
- **Existing tag.** On a `workflow_dispatch` (non-dry-run), the job fails fast if the tag already exists, so a collision is caught before building every package rather than at the final push.

### docker-publish

This job runs only on Linux when not a dry run, with `packages: write` (GHCR push) plus `id-token: write` + `attestations: write` (attestation signing).

1. Logs in to GHCR, and to Docker Hub only if `DOCKERHUB_USERNAME` is set (so fork PRs and credential-less runs still build anonymously).
2. Derives tags from `docker/metadata-action`: `type=sha`, the full semver, `major.minor`, a raw `latest` tag enabled **only when the release is not a prerelease**, and a raw `edge` tag enabled **only for prereleases** (the floating prerelease channel — see the tag table in [releasing.md](releasing.md)).
3. Downloads the per-arch install trees uploaded by `build-packages` and **assembles** the multi-arch (`linux/amd64` + `linux/arm64`, via QEMU) `runtime-assembled` target from them — no C++ recompile; only the Matter sidecar's TypeScript builds — pushing to GHCR (and Docker Hub when credentials are present), wrapped in a bounded retry (up to 3 attempts) so a transient Docker Hub CDN timeout does not fail the release. `--metadata-file` records the pushed image-index digest. (CI's from-source `docker-verify` remains the cold-build gate for the `runtime` target itself.)
4. **Attests the image by digest:** a keyless [build-provenance attestation](https://docs.github.com/actions/security-guides/using-artifact-attestations) (`actions/attest-build-provenance`, Sigstore/OIDC) and an SPDX **SBOM** attestation (`anchore/sbom-action` → `actions/attest-sbom`), both `push-to-registry: true` so they attach to the image in GHCR. Attesting by digest (not tag) binds the proof to the exact bytes pushed.
5. Runs a post-push smoke test: pulls the GHCR image and asserts `--version` contains the resolved version, for **both** architectures (arm64 under QEMU). Because `buildx build --push` pushes straight to the registry, this genuinely exercises the published artifact rather than a local cache.

### github-release

This job runs only when not a dry run, with `contents: write` (tag + release) plus `id-token: write` + `attestations: write` (attestation signing).

1. For a `workflow_dispatch` build, it pushes the resolved tag to `origin` at the end — the tag is created here, not at the start.
2. Downloads every `packages-*` artifact from `build-packages` (`merge-multiple: true`).
3. **GPG-signs the artifacts** (gated on `REPO_GPG_PRIVATE_KEY`, the repo-signing key): a detached `.asc` per binary, a signed `SHA512SUMS` manifest, and the exported public key, all added to the release. No-ops if the key is unset.
4. **Attests the packages:** a keyless build-provenance attestation and an SPDX SBOM attestation over the shipped binaries (the SBOM is also uploaded as a release asset). Verified by consumers with `gh attestation verify <file> --repo iainchesworthlabs/aqualink-automate`.
5. Runs `gh release create <tag> --generate-notes`, adding `--prerelease` when the release is a prerelease, and attaches the downloaded package files, signatures, checksums, and SBOM.

Both attestation mechanisms are described end-to-end for consumers in [SECURITY.md > Verifying build authenticity](SECURITY.md#verifying-build-authenticity).

See [docs/releasing.md](releasing.md) for the operator-facing release walkthrough.

## Release helpers (auto-tag.yml, suggest-version.yml, publish-repos.yml)

Three small workflows surround `release.yml`. None is part of the PR gate.

### suggest-version.yml

Propose-only. On a `develop` → `main` release PR (`pull_request` into `main`, types opened/synchronize/reopened) it runs `scripts/next-version.sh --markdown` against the full history + tags and upserts the result as a sticky PR comment plus a job summary. It **never creates or pushes a tag** — the human still decides the version and pushes it (see the pre-release checklist in [releasing.md](releasing.md)). The same script is runnable locally: `scripts/next-version.sh`.

### auto-tag.yml

Opt-in tag advancement. It triggers on every push to `main`, but the single job runs **only when the repo variable `AUTO_TAG_ENABLED` is `"true"`** — by default it does nothing and versions are tagged by hand. When enabled, it advances **only the prerelease counter** (`vX.Y.Z-<channel>.N` → `.N+1`, channel from `AUTO_TAG_CHANNEL`, default `beta`) and pushes the tag, which fires `release.yml` exactly like a manual tag push. Everything else stays a human decision by design: it refuses to invent a first tag, bump the base version, or switch channels, and it skips when there are no new commits since the last tag or when the delta is docs-only (same classifier as `ci.yml`'s `changes` job — a docs merge must not trigger a redundant binary release).

### publish-repos.yml

Publishes the GPG-signed **APT** (reprepro) and **DNF** (createrepo_c) package repositories to the `gh-pages` branch, so users can `apt install` / `dnf install` and receive upgrades. It is a reusable workflow invoked by `release.yml`'s `publish-repos` job right after the GitHub release is created — a `release: published` trigger would never fire, because GitHub suppresses events for actions performed with the default `GITHUB_TOKEN` — and it is also dispatchable with a `tag` input to (re)publish an existing release. It downloads the release's `.deb`/`.rpm` assets, signs each `.rpm` in place (`rpm --addsign`; the DNF repo advertises `gpgcheck=1`, a per-package check), builds both repos, removes old versions, signs the repo metadata, and publishes the full content of the branch. **It no-ops until the `REPO_GPG_PRIVATE_KEY` secret is configured** — the one-time setup and operator walkthrough live in [releasing.md](releasing.md).

The job runs on `ubuntu-latest`, so its toolchain moves with the runner image (26.04 ships rpm 6.0.1, GnuPG 2.4.8, createrepo_c 1.2.1, reprepro 5.3.x; 24.04 had rpm 4.18, createrepo_c 0.17). Because the signing path only runs at release time, three things are deliberately written so an image bump cannot change behaviour:

- **RPM signing uses rpm's supported macros only** — `%_gpg_name`, `%_gpg_digest_algo`, `%_gpg_sign_cmd_extra_args` (`--batch --pinentry-mode loopback --passphrase-fd 3`) and an absolute `%__gpg` in `~/.rpmmacros` — and **never overrides `%__gpg_sign_cmd`**. That macro's shape differs between generations: rpm 4.x runs `execve(argv[0], argv+1)`, so its stock value carries a literal extra `gpg` token as gpg's `argv[0]`; rpm 6.x runs `execve(argv[0], argv)` with a parametric macro (`%1` plaintext, `%2` signature file) and no such token. A hand-written override for one breaks the other — a literal `gpg` on rpm 6 reaches gpg as a *filename*, gpg stops parsing options (`Note: '--batch' is not considered an option`) and `rpm --addsign` dies with `gpg exec failed (2)`. That is what failed the v0.17.0-beta.2 repo publish when `ubuntu-latest` moved to 26.04. `%__gpg` stays pinned to `command -v gpg` because the stock value is `/usr/bin/gpg2` on 22.04/24.04.
- **The post-sign `rpm --checksig` runs against a private throwaway rpm database** (`--dbpath "$(mktemp -d)"`). rpm 6 defaults to the root-owned `/var/lib/rpm`, so a plain `rpm --import` as the runner user fails there (rpm 4.x fell back to `~/.rpmdb`). An unsigned package still reports only `digests OK` and fails the publish.
- **`createrepo_c` is run with `--general-compress-type gz`.** createrepo_c ≥ 1.0 defaults to zstd metadata (and no longer writes the sqlite databases), which `yum`/older `zypper` clients cannot read, while the repo has always been served as `.xml.gz`. (`--compress-type` is the wrong flag — it only covers comps/updateinfo.)

**Old versions.** GitHub Pages has a limit of 1 GB and each version adds about 54 MB, so the job keeps the newest five versions (`KEEP_VERSIONS`). `cicd/repo/prune-packages.py` removes an older package file only when the GitHub release of that version has the same package, so each version stays available on the releases page. A package that is not there stays, with a warning. The job replaces the content of the branch with its checkout (`keep_files: false`), because with `keep_files: true` the removed files would come back. For this reason, a checkout that fails stops the job.

To reproduce the signing step without a release, run it in a container of the runner's OS (`docker run --rm -it ubuntu:26.04`), install `rpm gnupg`, generate a throwaway key, write the same `~/.rpmmacros`, and `rpm --addsign` a locally built `.rpm`; or, against the real runner and the real gh-pages state, dispatch a **dry run**: `gh workflow run publish-repos.yml -f tag=<an existing release tag> -f dry_run=true` runs every step (key import, `.rpm` signing, `reprepro`/`createrepo_c` on top of the current gh-pages tree, signature verification) except the final push, and reports "nothing was pushed" in the job summary. Run one after a runner-image change, or before cutting a release, so tooling breakage shows up ahead of release day. `release.yml` never sets `dry_run`, so a release always publishes.

`docs.yml` also writes to the `gh-pages` branch. The package files (`apt/`, `rpm/`, `key.gpg` and the `install-*.sh` scripts) belong to this workflow. All other pages there redirect to the new site and belong to the `redirects` job of `docs.yml`. The two use the same concurrency group, `publish-repos`, because this workflow writes a full checkout of the branch back (see [Docs site](#docs-site-docsyml)).

## automated-codescanning.yml

Code scanning is slow (each scanner does a full compile) and was previously the heaviest thing on the PR critical path, so it does not run on PRs at all: it runs **nightly**, matrixed over `main` and `develop`, on the org's shared self-hosted fleet (also used by other repos — see [ci-self-hosted-runners.md](ci-self-hosted-runners.md)). `ci.yml`'s build/test/e2e matrix remains the per-PR correctness gate; this workflow is detection, not a merge gate.

### Triggers

```yaml
on:
  schedule:
    - cron: '7 4 * * *'   # nightly, 04:07 UTC
  workflow_dispatch:
```

04:07 UTC is deliberately off the top of the hour (dodges cron-minute congestion) and offset from the `ac3forge` repo's 02:00-04:00 UTC nightly window on the same shared self-hosted fleet. A nightly run against `main` on its own ref also keeps the **default-branch security baseline** current (the Security tab / CodeQL "tool status"): the old dedicated `push: [main]` trigger existed only for that — a `pull_request` SARIF upload is recorded against the throwaway `refs/pull/N/merge` ref and never updates `main`'s baseline — and is redundant now that a nightly scan touches `refs/heads/main` directly every night.

None of these jobs is a required status check on `develop` or `main` (verified via `gh api .../branches/<branch>/protection`), so removing them from `pull_request`/`push` stranded no PR.

### Branch matrix

Every job below carries a `strategy.matrix.branch: ['main', 'develop']` axis instead of reacting to whatever ref triggered the workflow. This matters because `schedule` (and `workflow_dispatch`) always report `github.sha`/`github.ref` as the **default branch's** tip, regardless of what a job actually checks out — so each job:

1. Checks out `ref: ${{ matrix.branch }}` explicitly.
2. Captures the real commit via a `Resolve checked-out SHA` step (`git rev-parse HEAD`) immediately after checkout.
3. Passes that branch and SHA explicitly to whatever uploads results — `ref`/`sha` on `codeql-action/upload-sarif` and `codeql-action/analyze`, `-Dsonar.branch.name=${{ matrix.branch }}` on the SonarCloud scan — instead of relying on the (always-wrong-for-`develop`) ambient `GITHUB_REF`.

Artifacts shared between jobs in the same run (`e2e-coverage-xml`, plus the debug `sarif-results`/`sarif-file` artifacts) are suffixed `-${{ matrix.branch }}` so the two branch legs don't collide on upload.

### Jobs

| Job | Runs on | Scanner |
|-----|---------|---------|
| `CodeScanning_CodeQL` | Linux (**`big`**) | CodeQL (`c-cpp`). Runs its own full build, filters the SARIF to `src/**`, and uploads to the Security tab. Routed to `linux_runner_big`: CodeQL instrumentation plus a full C++ build has twice been killed mid-build on a GitHub-hosted runner (at 108 min and at 2h33m). The fleet has only **one** big Linux runner, so the `main` and `develop` legs of this job serialize (~170-240 min combined) — a second big Linux runner would remove that; see [ci-self-hosted-runners.md](ci-self-hosted-runners.md). |
| `CodeScanning_CodeQL_JS` | Linux (GitHub-hosted) | CodeQL (`javascript-typescript`, `build-mode: none`) for the Alpine.js web UI (`assets/web/scripts`, `sw.js`) and the TypeScript Matter sidecar (`matter-bridge/src`). No compile, so it runs on `ubuntu-latest` (not the self-hosted C++ fleet); `.github/codeql/codeql-config-js.yml` scopes it to first-party source (vendored/minified libraries and `i18n/` data excluded). |
| `CodeScanning_E2ECoverage` | Linux | Builds a gcov-instrumented `aqualink-automate` (`config-linux-gcc-coverage`), drives the full Playwright mode sweep against it (see below), and `gcovr`s the `.gcda` into a SonarQube coverage report (`coverage-e2e.xml`) uploaded as the `e2e-coverage-xml-<branch>` artifact. |
| `CodeScanning_SonarCloud` | Linux (**GitHub-hosted, pinned**) | SonarCloud via build-wrapper over a coverage build (`config-linux-gcc-coverage`, `-DUSE_SONARQUBE=ON`). Runs its own full compile, produces the unit/integration coverage report, downloads the e2e report, and scans with **both** (`sonar.coverageReportPaths` comma-separated; Sonar merges line coverage). Tracks `main` and `develop` as separate long-lived branches in the SonarCloud UI (free on this public repo). |
| `CodeScanning_MSVCCodeAnalysis` | Windows (**`big`**) | MSVC code analysis (`NativeRecommendedRules.ruleset`) over the `config-windows-msvc` build, driven by `scripts/run-msvc-code-analysis.ps1` (see [MSVC code analysis driver](#msvc-code-analysis-driver)); uploads SARIF. Routed to `windows_runner_big`: with the third-party action's strictly serial analysis it took ~140 min per branch (the analysis step alone ~125 min), the longest job in CI; with the driver's concurrent analysis the 2026-12-05 verification run took ~80 min end to end (the analysis step 25 min for 476 translation units at 4 concurrent, the rest being the Release build). The fleet has **two** big Windows runners, so the `main` and `develop` legs run in parallel rather than serializing. A side effect of no longer competing for this pool per-PR: PR-time `ci.yml` Windows MSVC builds (which already route to `windows_runner_big`, see [_build.yml](#_buildyml)) now have the whole pair to themselves during working hours. |

**Coverage = unit + e2e.** The SonarCloud new-code coverage gate reflects what *both* test layers exercise. The unit/integration binary's coverage alone misses every line only the running app reaches (HTTP routes, WebSocket, MQTT, bootstrap), which read as uncovered and depressed the gate. `CodeScanning_E2ECoverage` instruments the app, drives the Playwright suite against it (the app exits cleanly on Playwright's `SIGTERM` — see `gracefulShutdown` in `playwright.config.ts` — so gcov flushes `.gcda`), and emits a second report. `CodeScanning_SonarCloud` `needs:` it and merges the two; if the e2e job fails, the scan still runs with unit-only coverage (it never drops the whole gate).

**The coverage mode sweep.** The job runs the six `e2e-ui` modes from [ci.yml](#ciyml) plus seven more that exist to reach code the default modes cannot. Every mode step is `continue-on-error` — this job harvests coverage, it is not a functional gate (`e2e-ui` is), so a spec flake must not discard coverage already written:

| Run | Env set | Exercises |
|-----|---------|-----------|
| TLS (https) | `AQUALINK_TLS=enabled` | the default (non-identity) suite over an HTTPS origin (self-signed cert auto-provisioned) — the server's TLS/SSL session path and certificate self-provisioning |
| bootstrap admin | `AQUALINK_AUTH_MODE=enabled`, `AQUALINK_BOOTSTRAP_ADMIN=…`, `AQUALINK_BOOTSTRAP_ADMIN_PASSWORD=…`, `npx playwright test e2e/admin.spec.ts` | headless `--bootstrap-admin` start-up provisioning; admin.spec then logs in against the seeded admin |
| open bind — warning | `AQUALINK_OPEN_BIND=warn` | non-loopback bind (0.0.0.0) with auth off → the open-control-plane start-up warning |
| open bind — ack | `AQUALINK_OPEN_BIND=ack` | as above plus `--insecure-no-auth` → the acknowledged-posture branch |
| MQTT (broker + HA discovery) | `AQUALINK_MQTT=enabled`, `npx playwright test e2e/mqtt.spec.ts` | the only e2e mode that exercises the MQTT layer: Playwright starts a loopback broker and the app runs `--mqtt --home-assistant` against it (MqttClient, MqttIntegration, MqttHub, HA auto-discovery) |
| equipment cache persisted | `AQUALINK_EQUIPMENT_CACHE=<file>` | the equipment-cache load-or-init + write-scheduling paths, skipped by the in-memory default |
| preferences persisted | `AQUALINK_PREFERENCES_FILE=<file>` | the preferences load/persist path against a real file rather than in-memory only |

### MSVC code analysis driver

`CodeScanning_MSVCCodeAnalysis` runs MSVC C++ Code Analysis through its own script, `scripts/run-msvc-code-analysis.ps1`, rather than the third-party `microsoft/msvc-code-analysis-action`. That action was last released in 2023-07, declares a Node 16 runtime and publishes its output with the deprecated `::set-output` command; it only kept working because GitHub force-upgrades old Node actions to a newer runtime, which is not something to build a nightly security scan on. The driver does the same job in first-party, auditable code:

1. The job builds the `config-windows-msvc` preset first (a full Release build), so `build/config-windows-msvc/compile_commands.json` exists (`CMAKE_EXPORT_COMPILE_COMMANDS` is `ON` in the root `CMakeLists.txt` and the Ninja generator the presets use writes it).
2. The script reads that file, drops every translation unit under the ignored paths (`deps`, `src/version`, `test`) and re-runs each remaining `cl.exe` command line with `/analyze:only /analyze:quiet /analyze:log:format:sarif`, the ruleset (`NativeRecommendedRules.ruleset`, resolved from the Visual Studio install that owns the compiler), and a per-file `/analyze:log`. Nothing is compiled to an object file, so the build tree is left untouched. Output-only flags (`/Fo`, `/Fd`, `/FS`, `/showIncludes`, `/WX`, `/MP`) are dropped from each command line; include directories under the ignored paths become `/external:I`, and system headers are excluded (`/external:W0`, `/analyze:external-`, `CAExcludePath`), so third-party code is not reported on.
3. It merges the per-file SARIF logs into one `results.sarif` in the build directory, de-duplicating identical results (a header finding would otherwise be reported once per translation unit that includes it), and publishes its path as the `sarif` step output. The two steps after it (`github/codeql-action/upload-sarif` and the `sarif-file-<branch>` artifact upload) consume `steps.run-analysis.outputs.sarif`, exactly as they did with the action.

The script fails the step if any translation unit fails to analyse (a compiler error, or a per-file timeout, default 30 minutes), rather than uploading a partial analysis as if it were complete. Translation units run concurrently, `min(CPUs / 2, RAM-GB / 4)` at a time by default (4 on the 8 vCPU / 24 GB `big` runner, leaving headroom for the other tenant of that one machine) — the action ran them strictly one after another. `-Parallelism` overrides it.

**It must run under Windows PowerShell 5.1.** The step is `shell: powershell`, not `pwsh`, because the self-hosted Windows runner image does not ship PowerShell 7 (the same reason `setup-msvc-env` is written for 5.1); the script is deliberately free of 7-only syntax and also runs under PowerShell 7. It needs the MSVC environment (`INCLUDE`/`LIB`) that the `setup-msvc-env` step exports to `$GITHUB_ENV`, the same requirement the Build step has. That step runs on GitHub-hosted runners as well, because `run-cmake` loads the environment only for its own steps.

**Running it locally** (from a Visual Studio developer shell, after configuring and building the Release preset — see [INSTALL.md](INSTALL.md)). `-Include` takes wildcard patterns over repo-relative source paths and `-Limit` caps the count, so a subset runs in seconds:

```powershell
./scripts/run-msvc-code-analysis.ps1 -BuildDir build/config-windows-msvc `
    -IgnoredPaths deps, src/version, test `
    -Include 'src/jandy/devices/*' -OutputPath $env:TEMP/results.sarif
```

**Dispatching it from a branch.** The script comes from the ref the *workflow* runs from, not from the scanned tree. A dedicated `Fetch MSVC analysis driver (workflow ref)` step sparse-checks-out just `scripts/run-msvc-code-analysis.ps1` at `github.sha` (the dispatched branch's tip; the default branch's tip for the nightly `schedule`) into `.msvc-analysis-tools/`, and the analysis step runs it from there with `-SourceRoot` still pointing at the scanned `matrix.branch` tree. So a `workflow_dispatch` of a branch that changes the script exercises that branch's script against `main` / `develop`'s source, and a dispatch from `develop` before the script has reached `main` still works for the `main` leg. (The local composite actions under `.github/actions/` are different: they are read from the scanned tree, so a branch that adds a new one cannot be dispatched until `main` and `develop` have it.) Note that such a dispatch uploads its SARIF to the scanned branch's ref, exactly like the nightly.

## Supply-chain scanning (trivy.yml, osv-scanner.yml, scorecard.yml)

Three lightweight workflows cover the supply-chain surfaces the compile-heavy `automated-codescanning.yml` does not. Unlike the code scanners, they run on GitHub-hosted `ubuntu-latest` (free for public repos, no self-hosted runner), need no C++ build, and publish to **Security > Code scanning**. None fails a PR — a finding surfaces in the Security tab rather than blocking the merge.

| Workflow | Scanner | Covers | Triggers |
|----------|---------|--------|----------|
| `trivy.yml` | [Trivy](https://github.com/aquasecurity/trivy-action) | The runtime **container image**: Ubuntu base packages + NodeSource Node + the Matter sidecar's `node_modules`. Builds only the `runtime-base` Docker stage (no C++ `ci` compile), which is exactly that OS/Node surface. Reports fixable HIGH/CRITICAL. `runtime-base` runs `apt-get upgrade`, so a finding in an Ubuntu package normally clears when the image is next built. | PR/push touching `Dockerfile`, `matter-bridge/**`, etc.; weekly cron; dispatch |
| `osv-scanner.yml` | [OSV-Scanner](https://github.com/google/osv-scanner-action) | Declared **dependencies** vs. the OSV database. The only scanner that reads the **vcpkg C++ manifest** (`vcpkg.json`) — Dependabot has no vcpkg ecosystem — plus the npm lockfiles. Uses the upstream reusable workflow, which uploads its own SARIF. | PR/push touching `vcpkg.json`, `**/package-lock.json`, etc.; weekly cron; dispatch |
| `scorecard.yml` | [OpenSSF Scorecard](https://github.com/ossf/scorecard-action) | **Supply-chain posture**: Action SHA-pinning, branch protection, token permissions, dangerous-workflow patterns, dependency tooling. `publish_results: true` feeds the public Scorecard badge/API. | `branch_protection_rule`; push to `main`; weekly cron; dispatch |

Division of labour with the existing tooling: **CodeQL / SonarCloud / MSVC** scan first-party source; **Dependabot** *updates* the Actions + npm manifests (and raises its own vulnerability alerts for them); **OSV-Scanner** closes the vcpkg gap Dependabot cannot see; **Trivy** covers the image layers no source or manifest scanner reaches. The vcpkg-built C++ libraries inside the image carry no package metadata for Trivy to match, so OSV-Scanner (reading the manifest) is what covers them — the two do not overlap.

The two PR-facing workflows (`trivy.yml`, `osv-scanner.yml`) still run on `pull_request` (unlike `automated-codescanning.yml`, which moved to nightly-only — see above) and carry their own promotion-PR skip and fork-PR gating, the same pattern `automated-codescanning.yml` used before that move. `scorecard.yml` does not run on `pull_request` at all (its checks are repository-level and need a token a fork PR lacks). The weekly crons are staggered (22:17 / 22:27 / 22:37 UTC) so they do not all contend at once.

### Scorecard hardening applied

Two Scorecard checks are satisfied structurally rather than per-finding:

- **Token permissions** — every workflow declares `permissions: {}` (deny-all) at the top level and re-grants the minimum `write` scope on the single job that needs it (e.g. `contents: write` on the tag/publish jobs, `actions: write` on the cache-cleanup job, `security-events: write` on the SARIF-upload jobs). A top-level write is what Scorecard penalizes; a narrowly job-scoped write is the recommended pattern and the residual per-job grants are the least privilege each job genuinely requires.
- **Pinned dependencies** — the external base images in the root `Dockerfile` (`ubuntu:26.04`, `node:26-bookworm-slim`) are pinned by `@sha256:` digest. `.github/dependabot.yml` carries a `docker` ecosystem entry so Dependabot advances those digests weekly — a digest pin without an update path would otherwise freeze the image onto a stale, unpatched base. (Internal `FROM <stage>` references and the GitHub-hosted runner toolchains are not digest-pinnable and are not flagged as real findings.) The docs build's `pip install` is hash-pinned too (`scripts/requirements-docs.txt`, installed with `--require-hashes`; see the docs-site section above). One finding is **accepted and dismissed in the Security tab rather than fixed**: the Home Assistant add-on Dockerfiles (`aqualink-automate/` and its generated `aqualink-automate-edge/` twin) start `FROM ghcr.io/iainchesworthlabs/aqualink-automate:${BUILD_VERSION}`. The Supervisor supplies `BUILD_VERSION` (the add-on's `config.yaml` `version`) at build time, and the image at that tag only exists once `release.yml` has published it, so no digest can be committed to the repository without breaking the version-derived base-image contract described in the Dockerfile header. Scorecard reports it as "containerImage not pinned by hash"; treat that alert as expected.

## Fuzzing (fuzzing.yml)

`fuzzing.yml` runs the libFuzzer harnesses over the app's **untrusted-input parsers** — the RS-485 protocol decoders (Jandy + Pentair message deserialisers) plus the schedule/WebSocket JSON, MQTT payload, config, query-string, JWT, duration, and replay-line parsers — the one supply-chain surface the posture scanners above cannot reach, because it is a *runtime* property of first-party parsing code. It builds the `config-linux-llvm-fuzzing` preset (Clang + `-fsanitize=fuzzer,address`), seeds each harness's corpus (the decoder corpora come from the recorded `test/fixtures/**/*.cap` captures), and fuzzes each harness for a bounded time; a crash fails the job and uploads the reproducer as an artifact. This gives the OpenSSF Scorecard **Fuzzing** check a genuine signal rather than a posture tick.

- **Triggers:** weekly cron (`47 22 * * 1`, staggered after the supply-chain crons); `pull_request` touching a fuzzed parser's source (`src/jandy/**`, `src/pentair/**`, and the fuzzed `src/core/` subsystems) or the fuzzing scaffolding (`fuzz/**`, `cmake/Fuzzing.cmake`); and `workflow_dispatch` (with a `max_total_time` input). It is **not** a required gate — a bounded run is best-effort reassurance, but any crash it does find is a real bug.
- **Matrix:** one job per harness — ten of them, `fuzz-jandy-message` through `fuzz-replay-line` (the full list lives in [fuzzing.md](fuzzing.md)) — on the GitHub-hosted `ubuntu-latest` (or `vars.RUNNER_LINUX`), with the same fork-PR gating as the build jobs.
- A crash is handled per the bug-fix discipline: fix the decoder + add a regression test, never weaken the parser. Full harness/corpus/run docs: [fuzzing.md](fuzzing.md).

## cache-prune.yml

This workflow keeps the Actions cache inside its 10 GB quota with the `prune-actions-cache` action of `icl-common-infra`.

- **Triggers:** a pull request closes; every six hours; `workflow_dispatch`, with a `dry-run` input and a `purge` input (a key prefix to delete on every ref).
- **Action:** Deletes the entries of refs that no longer exist, and the older generations of each cache family on a ref. The newest entry of each family stays, and so does an entry read in the last 20 minutes.

## Dependabot auto-merge (dependabot-auto-merge.yml)

Routine dependency bumps merge themselves. `.github/dependabot.yml` raises one grouped weekly PR per ecosystem (GitHub Actions, npm root, npm `matter-bridge/`, Docker digests) against `develop`; A new release waits seven days (`cooldown`) before it is proposed. `dependabot-auto-merge.yml` runs on each Dependabot PR and — for non-major updates — enables GitHub **auto-merge** (squash) via `gh pr merge --auto`. GitHub then performs the merge only once every **required** status check passes ("Branch Name", which exempts `dependabot/**` heads, and the aggregated "CI Status"), so nothing lands without the full build/test matrix going green.

- **Major bumps stay manual.** `dependabot/fetch-metadata` reports the *highest* update type in a grouped PR, so any group containing a semver-major update is left open for review. A major update of a GitHub Action comes in a PR of its own, so it does not hold up the grouped minor and patch updates. Digest-only bumps (the Docker group) carry no semver level and auto-merge.
- **SonarCloud is expected to fail on Dependabot PRs** (Dependabot-triggered runs receive Dependabot secrets, not repo secrets such as `SONAR_TOKEN`). It is not a required check, so it does not hold up the merge.
- The squash commit takes the PR title, which Dependabot already emits in Conventional Commit form (`ci:`/`build:` prefixes configured in `.github/dependabot.yml`).
- Requires the repository setting **Allow auto-merge** (Settings > General > Pull Requests), which is enabled on this repo.

## Attribution footers (strip-footers.yml)

Claude Code web sessions add an attribution footer to each pull request body, issue, comment and review they save, whatever the repository settings say. `strip-footers.yml` calls the reusable `strip-footers.yml` workflow of [`icl-common-infra`](https://github.com/iainchesworthlabs/icl-common-infra), which edits the text and removes the footer just after it is saved.

- Only whole lines that are attribution are removed. The same words inside a sentence or a fenced code block stay. A comment that holds nothing else is deleted.
- GitHub runs the `issues` and `issue_comment` events from the default branch only, so a change to the triggers for those takes effect once it reaches `main`.
- Pull requests from a fork or from Dependabot keep their body, because the token is read-only there.
- Commits are not touched. `.claude/settings.json` turns off the commit and pull request attribution of a session that reads it; the rule itself is in [CONTRIBUTING.md](CONTRIBUTING.md#no-attribution-trailers).

## Docs site (docs.yml)

The site <https://iainchesworthlabs.com/aqualink-automate/> has the product pages (home, Support, Privacy) and the documentation. **Zensical** builds it from the Markdown in `docs/`. It reads `mkdocs.yml`, where `nav` selects the pages. The site is one of the product sites of [icl-site](https://github.com/iainchesworthlabs/icl-site), which has the bucket, the CloudFront distribution, the deploy roles, and the shared header, footer and stylesheet.


- **Pull requests** into `develop` or `main` that change the site build it, check it, and publish a preview at `https://iainchesworthlabs.com/_preview/aqualink-automate/pr-<n>/`. The preview goes when the pull request closes. A pull request from a fork or from Dependabot gets no preview.
- **Production** is the branch `site`. A push to it builds the site and publishes it. Two workflows move the branch, with the App token of the release bot:
  - `release.yml` moves it to the tag of each release, betas included. This needs a tag event: a release that you start by hand with `workflow_dispatch` does not move `site`.
  - `publish-site.yml` copies the files in `tools/docs/site_paths.json` from `develop` when they change. These are the product pages and the theme. The guides are not in the list, because a guide describes the behaviour of a release and goes live with it.
- **The `guard` job** refuses a push to `site` that changes other files, unless the push moves the branch to a release.
- **Old address.** The documentation was at `https://iainchesworthlabs.github.io/aqualink-automate/`. After each deploy, the `redirects` job makes sure that the new site is available, and then replaces the old pages with redirects to the same path (`tools/docs/build_redirects.py`). The signed APT/DNF repositories stay at the old address, because each installed system has it in its package manager.
- **Checks.** `tools/docs/check_site.py` checks the links in the built HTML, the canonical addresses, and that no page loads a resource from another site. See [tools/docs/README.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/tools/docs/README.md).
- **Build:** `pip install --require-hashes -r scripts/requirements-docs.txt` — the Zensical pin plus its whole dependency closure, every file hash-pinned (OpenSSF Scorecard's Pinned-Dependencies check, and pip refuses any artefact whose digest is not listed). An unpinned install let a Zensical release change link-resolution behaviour between the PR that last touched the docs and the promotion that published them, so bump it deliberately: edit the pin in `scripts/requirements-docs.in`, regenerate `requirements-docs.txt` with the `uv pip compile … --generate-hashes` command in its header, and run `zensical build --strict` locally. Then `zensical build --strict` — broken internal links/anchors and other warnings **fail the build** instead of shipping a broken page. `theme.variant: classic` in `mkdocs.yml` keeps the Material appearance the brand skin (`overrides/`, `docs/stylesheets/aqualink.css`) is built for; Zensical's own default is a different, newer theme.
- **`exclude_docs` and Zensical.** As of 0.0.60 Zensical did not honour `exclude_docs`: it built every page under `docs_dir`, so `design/`, `refactoring/`, `alwin32/` and the other entries in `mkdocs.yml`'s `exclude_docs` block were built as real, unlinked pages, and the **Prune docs excluded from the published site** step (`scripts/zensical-prune-excluded.py`) deleted them from `site/` afterwards. **As of 0.0.70 (the pinned version) Zensical honours `exclude_docs` natively**, so the prune step reports `Pruned 0/N` and is a defensive no-op; it can be dropped (with the script and its `paths` entry) once the pin is known to stay on a version with native support.
- **Linking to files outside `docs/`, or into excluded content.** `--strict` resolves every relative link against the *documentation* tree, not the repository. A link into content held back by `exclude_docs` (for example `design/ha-companion-package.md`) fails the build with `page does not exist`, because the excluded page is not part of the build — this is exactly what failed the first publish after the Zensical migration (#216). A link to a repository file outside `docs/` (such as `../docker-compose.yml`) likewise cannot resolve on the published site even though it resolves on GitHub. Use an absolute `https://github.com/iainchesworthlabs/aqualink-automate/blob/main/…` URL for both. With the strict build now running on pull requests, the PR fails instead of the release.
- **No social-preview cards.** The old `social` plugin (Open-Graph/Twitter card generation) isn't supported by Zensical yet; it was dropped along with the MkDocs Material dependency rather than kept as dead config. Revisit if Zensical adds native support.

### Set up the site

Do these steps one time. Until the secrets are set, the deploy job gives a warning and publishes nothing, and the old pages stay.

1. In icl-site, run `deploy-infra` after `aqualink-automate` is in `infra/lib/apps.ts`. This makes the deploy roles.
2. Set the OIDC subject claim of this repository to the keys `repo`, `context` and `event_name`:
   `gh api -X PUT repos/iainchesworthlabs/aqualink-automate/actions/oidc/customization/sub -F use_default=false -f 'include_claim_keys[]=repo' -f 'include_claim_keys[]=context' -f 'include_claim_keys[]=event_name'`
3. Set the repository secrets `DOCS_ROLE_ARN`, `DOCS_PREVIEW_ROLE_ARN`, `DOCS_BUCKET` and `DOCS_DISTRIBUTION_ID` from the outputs of the icl-site stack.
4. Create the branch `site` from `develop` to publish immediately. As an alternative, the next release creates it. The secrets `RELEASE_BOT_APP_ID` and `RELEASE_BOT_PRIVATE_KEY`, which the workflows use to move the branch, come from the organisation.
5. Add the ruleset `site-publish-only`, the same as in the other product repositories: only the release bot can create, move or delete the branch `site`. Do this after step 4, because the ruleset prevents it.
6. Run `site-deploy` in icl-site again, so that the tile on the company site links to the new pages.

## Home Assistant add-on validation (homeassistant-addon.yml)

Validates the Home Assistant add-on wrapper — the repo-root `repository.yaml` plus the stable `aqualink-automate/` and generated `aqualink-automate-edge/` channels (see [homeassistant-addon.md](homeassistant-addon.md)) — whenever it changes: `push` to `main`/`develop` and `pull_request` into `develop`/`main`, path-filtered to the add-on files and their generator/sync scripts.

One `validate` job (GitHub-hosted, no third-party actions to pin) checks, in order:

1. **YAML parses** — `repository.yaml`, both channels' `config.yaml`, and every translation catalog.
2. **The Edge channel is generated, not hand-edited** — re-runs `scripts/gen-homeassistant-edge-addon.ps1` and fails on any diff, so the two channels can never drift by hand.
3. **Options translations cover `config.yaml`** — every locale must document exactly the schema keys (`configuration:`) and ports (`network:`), no missing and no extra (mirrors the web UI's i18n key check).
4. **`run.sh` passes shellcheck.**
5. **Version present and readable** — each channel's `config.yaml` carries a parseable `version:`, via `scripts/sync-homeassistant-addon-version.ps1 -Check`. The Dockerfile derives its base-image tag from that version through `BUILD_VERSION`; there is no `build.yaml`. Pinning that version to the *release* version happens in `release.yml` (`-Check -Channel <c> -Version <v>`), not here. The same script is the single writer in set mode, so CI and release can never disagree about the format.

The add-on wrapper **images** are published by `release.yml`'s `homeassistant-addon-publish` job, not by this workflow.

## Home Assistant companion package validation (ha-companion.yml)

Validates the Home Assistant companion package — the blueprints, helpers package, and dashboard under `homeassistant/companion/` (see [homeassistant-companion.md](homeassistant-companion.md)) — on `push` to `main`/`develop` and `pull_request` into `develop`/`main`, path-filtered to the companion tree, `scripts/check-ha-companion-entities.ps1`, and the workflow itself.

One `validate` job (GitHub-hosted) checks, in order:

1. **YAML lint** — `yamllint` with the relaxed profile and line-length off (Home Assistant YAML carries custom tags like `!input` and long Jinja lines).
2. **Entity references match the manifest** — `scripts/check-ha-companion-entities.ps1`: every active `*.aqualink_automate_*` reference in companion YAML must exist in `entity-manifest.json`; install-specific (panel-label) entities may only appear in commented examples or as blueprint inputs. The manifest itself is locked to `src/core/mqtt/ha_discovery.cpp` by `TestSuite_HaDiscovery_CompanionManifest` in the unit suite, closing the loop code → manifest → shipped YAML.
3. **Real schema validation** — assembles a scratch config (the helpers package, every blueprint instantiated by the `test-harness/` automations, and the documented `history_stats` recipes) and runs `hass --script check_config` in the official Home Assistant container. The step fails on a non-zero exit **or any logged ERROR line**: `check_config` exits 0 when a blueprint expands into an invalid automation, so the exit code alone is not a sufficient gate.

The companion **bundle** (`aqualink-automate-homeassistant-companion-<version>.zip`) is shipped by `release.yml`, not by this workflow — see [releasing.md](releasing.md).

## Self-hosted runners

Every Linux and Windows job that can build on the self-hosted fleet reads its runner labels
from a shared `check-runners` job (`_check-runners.yml`), which **live-checks** whether a
matching self-hosted runner is actually available right now — not a static "self-hosted
is configured" switch. macOS always runs on `macos-latest` (GitHub-hosted); the arm64 Linux
row of `_build.yml` stays on the static `RUNNER_LINUX_ARM` override (no self-hosted arm64
runner exists in the current fleet to check against).

`check-runners` emits **four** label arrays, not two. `linux_runner` / `windows_runner` are
the ordinary shared-fleet outputs. `linux_runner_big` / `windows_runner_big` additionally
require the `big` label — the oversized runners (8 vCPU / 32 GB, 48 GB data disks) in the
org-scoped `Labs CI Big Runners` group, provisioned because the heavy legs OOM-killed and
filled the disks on the shared shape. Only `CodeScanning_CodeQL (c-cpp)` and
`CodeScanning_MSVCCodeAnalysis` use them; routing *every* heavy leg there measures out
slower than leaving them parallel on GitHub-hosted. The Linux side is currently a single
machine, so anything that lands two jobs on it (e.g. `automated-codescanning.yml`'s
`main`/`develop` branch matrix on `CodeScanning_CodeQL`) serialises; the Windows side
currently has **two** machines, so the equivalent MSVC branch matrix runs in parallel. This
is fleet state, not a fixed property of the label — re-check
`gh api orgs/<org>/actions/runners` before relying on either count.

Full design, the fork-PR gating, the two-part live check (repo-level, then optional
org-level via `ORG_RUNNERS_TOKEN`), the `big` routing arithmetic and its two known sharp
edges are documented in
[ci-self-hosted-runners.md](ci-self-hosted-runners.md) — this section is the short summary.

### vcpkg disk hygiene

vcpkg keeps `deps/vcpkg/buildtrees` and `deps/vcpkg/packages` after every port build,
and nothing prunes them — `_build.yml`'s self-hosted `Clean workspace` step does
`rm -rf build install` and deliberately leaves `deps/vcpkg` alone. On a persistent
runner they therefore grow monotonically (~6.2 GB measured; OpenSSL's buildtree alone
~1.0 GB, `boost-test` next at 425 MB), until a build dies:

```
ld.bfd: final link failed: No space left on device            # Linux, at [723/726]
fatal error C1085: Cannot write compiler generated file ...   # MSVC
  : No space left on device
```

Note the Linux case: all 726 objects compiled and it died at the **link** — so this is
disk, not the memory pressure described above.

The `core` preset therefore sets:

```json
"VCPKG_INSTALL_OPTIONS": "--clean-buildtrees-after-build;--clean-packages-after-build"
```

**It must be a preset `cacheVariable`, never a `-D` argument.** `VCPKG_INSTALL_OPTIONS`
is a CMake *list*, so its elements are `;`-separated. Passing `-DVCPKG_INSTALL_OPTIONS=a;b`
through `lukka/run-cmake`'s `configurePresetAdditionalArgs` fails, because that action
invokes cmake via a shell, which splits on `;` — macOS/Windows Configure died at exit 127
with `/bin/sh: --clean-packages-after-build: command not found`. That is exactly how an
earlier attempt was reverted. A `cacheVariable` never reaches a shell, so the `;` survives
as a list separator — the same channel already carries `"CMAKE_CONFIGURATION_TYPES":
"Debug;Release"` without trouble.

`scripts/check-vcpkg-cleanup.ps1` (CI job **vcpkg Disk Hygiene**, gated by `CI Status`)
enforces all three parts: the option is present on `core`, every concrete preset still
inherits `core`, and no workflow passes it via `-D`.

**Reclaiming what already accumulated.** The `cacheVariable` only prevents *future* growth,
and the volumes were already full. Every self-hosted `Clean workspace` step therefore also
does:

```bash
rm -rf deps/vcpkg/buildtrees deps/vcpkg/packages
```

`deps/vcpkg` persists between jobs on a self-hosted runner — that is why the clean step
exists at all — so those two directories carry residue from every previous run. Both are
pure intermediates: the binary cache lives in `$HOME/.cache/vcpkg/archives` and is
untouched, so ports still restore from cache rather than rebuilding. `downloads/` is
deliberately **not** pruned — on self-hosted it is redirected to the size-capped persistent
cache, so clearing it would force re-downloads for no disk win.

This is self-healing across the fleet: a job reclaims whichever host it lands on, so all
runners get cleaned as work naturally distributes, with no fleet-side operation and no
manual intervention.

**Still out of scope:** a prune on the runner supervisor's *recycle* would reclaim even on
runners this repo never schedules onto. That lives in `iainchesworthlabs/ci-runners`.

### Why SonarCloud is pinned to GitHub-hosted

`CodeScanning_SonarCloud` does **not** go through `check-runners`. It exhausts the shared
Linux guests during the scan phase, and the failure names its own axis:

```
##[error]Action failed: ENOSPC: no space left on device, write
```

**Disk, not memory** — an earlier reading of this attributed it to the CFamily analyzer's
memory footprint scaling with changeset size. That was wrong; the log is explicit.

The controlled comparison holds the changeset constant and varies only the runner (same PR,
41 files, same workflow):

| Runner | Result |
|---|---|
| `ubuntu-latest` | ✅ 77 min |
| `tf-gh-linux-runner-08` (shared) | ❌ 33 min — `ENOSPC` during the scan |

Critically, that failing run **already contained the vcpkg reclaim**, so this is not residual
accumulation. Confirmed step-by-step on a 12 GB shared guest:

```
[success] Clean workspace (self-hosted)   <- the reclaim ran
[success] Configure
[success] Build with build-wrapper        <- completed, reached [724/725]
[failure] Run SonarCloud scan             <- ENOSPC
```

**This is a peak-demand problem, not a growth problem, and that distinction is why more
reclaiming cannot fix it.** The reclaim runs at the *start* of a job. SonarCloud's peak disk
demand is at the *end*: build-wrapper's output, `compile_commands.json`, `.scannerwork` and the
analysis cache all land after the reclaim has already happened. Freeing `buildtrees` up front
does not help a stage that fills the volume later — and that is true of *any* reclaim-once-up-front
approach, not just this one. The prune in `#162` stops the cache growing *across* runs, which is
real and still needed; this is a different constraint that the same volume cannot satisfy
*within* one run. The shared guests' 18 GB data volume is shared with the
size-capped persistent caches (ccache, vcpkg archives, vcpkg downloads), so the working space
actually available to a job is materially less than the raw figure, and less than a hosted
runner's dedicated disk. The precise breakdown has not been measured.

**Deliberately not routed to `linux_runner_big`.** The reflex is to send it after
`CodeScanning_CodeQL`, but `big` is one machine per OS that CodeQL already occupies for
~100 min per run; serialising the scan behind it would push Code Scanning's Linux path from
~96 min to ~140+. Hosted already works, costs nothing from the fleet, and leaves `big` for the
one leg that completes nowhere else.

Note this is the *opposite* conclusion to CodeQL's, from the same kind of evidence — which is
the point. CodeQL earns `big` because it completes **nowhere else**; SonarCloud does not,
because a cheaper shape already works.

**What this does not establish:** the largest changeset measured *successfully anywhere* is
41 files (77 min on hosted). A 71-file changeset on hosted is untested. If that fails too,
`big` becomes the answer after all — at which point the serialisation cost above is a known
price rather than a reason against.

### Build parallelism on the shared Linux fleet

Ninja defaults to `nproc + 2` and no preset in `CMakePresets.json` sets `jobs`, so an
8-vCPU guest builds at **-j10**. Measured per-TU cost for this codebase is **~1.09 GiB**
of `cc1plus` RSS (from an oom-killer dump: 10 concurrent `cc1plus` holding 10.9 GiB anon
RSS, page cache evicted to 17 MB, swap 0). Against the **11.7 GiB usable** on a 12 GB
shared Linux guest that leaves ~7% headroom, which the heaviest Boost/C++23 translation
units consume — the observed failure being a `runner shutdown` / `exit 143` deep into the
build.

Note the fleet's RAM:vCPU ratio did **not** change across the 2026-08-27 right-size
(1.5 GB per vCPU before and after). What broke is that Ninja's `+2` is **additive**, so it
overshoots by 25% at 8 cores against 6% at 32 — taking effective RAM-per-job from
~1.38 GiB to ~1.17 GiB.

Every Linux build leg therefore pins `CMAKE_BUILD_PARALLEL_LEVEL: 6` (`_build.yml`
including its in-container package build, `fuzzing.yml`, and the coverage builds in
`automated-codescanning.yml`). This is a **CI-only** cap — `CMakePresets.json` is
untouched, so developer machines keep Ninja's default. The variable is set to the empty
string on non-Linux legs, which CMake documents as "use the native tool's default".

`CodeScanning_CodeQL` is the one leg whose parallelism is **conditional**, because it must
track the runner it actually landed on:

```yaml
--parallel ${{ contains(needs.check-runners.outputs.linux_runner_big, 'big') && '8' || '4' }}
```

`linux_runner_big` falls back to `ubuntu-latest` whenever the *single* big Linux runner is
unavailable, and on a public repo that is 4 vCPU / **16 GB**. CodeQL's extractor wraps every
compile and roughly doubles per-TU RSS (~2.2 GiB), so a fixed `8` is ~17.6 GiB — comfortable
on the big runner's 32 GB and an OOM on the hosted fallback. Worse, a fixed `8` is *higher*
than the `nproc + 2 = 6` Ninja would have chosen there unaided, so hardcoding it made the
fallback path strictly worse than leaving it unset. That configuration already killed this
job twice on hosted (108 min at object 721/762, and 2h33m). `4` on the fallback is ~8.8 GiB.

`CodeScanning_MSVCCodeAnalysis` needs no equivalent for its *build*: that step sets no explicit
parallelism at all, so it self-corrects to `nproc + 2` on whichever runner it lands on. Its
*analysis* step sizes itself too (`min(CPUs / 2, RAM-GB / 4)` concurrent `cl.exe /analyze`
processes — see [MSVC code analysis driver](#msvc-code-analysis-driver)), so it also adapts to
the runner it lands on rather than needing a per-runner constant.

**Inside the Docker build, the cap has to be passed in.** `Dockerfile`'s own
`cmake --build --preset build-linux-gcc` never sees a workflow-level environment
variable, so it ran at `nproc + 2 = 10` on the 12 GB guests and OOM-killed the runner —
observed **deterministically at object 721/762** (`integration_test_scenarios.cpp`) on two
different hosts, which is what distinguishes it from per-host disk exhaustion. The
Dockerfile therefore takes `ARG CMAKE_BUILD_PARALLEL_LEVEL=""` (empty = the native tool's
default, so local builds are unaffected) and every caller that builds the `ci` stage passes
it:

| Call site | Target | Why |
|---|---|---|
| `ci.yml` *Build CI target* | `ci` | the build that OOM'd |
| `ci.yml` *Build runtime target* | `runtime` | `COPY --from=ci` — **must match the value above**, or it misses the layer cache just populated *and* rebuilds the `ci` stage uncapped |
| `release.yml` *Docker Publish* | `runtime-assembled` | also `COPY --from=ci` |

The HA add-on build in `release.yml` uses a different Dockerfile and does not build the C++
stage, so it needs nothing.

The general rule the conditional encodes: **an explicit `--parallel` must be justified
against every runner the job can resolve to, not just the intended one.** Where that is
awkward, leaving it unset is safer, because Ninja's default already tracks the hardware.

### Repository variables

Set these under **Settings > Variables > Actions**.

| Variable | Values | Applies to |
|----------|--------|------------|
| `RUNNER_LINUX_MODE` | `auto` (default), `self-hosted`, `github-hosted` | Every Linux job wired to `check-runners` |
| `RUNNER_WINDOWS_MODE` | `auto` (default), `self-hosted`, `github-hosted` | Every Windows job wired to `check-runners` (`_build.yml`, MSVC code analysis) |

Both `_MODE` variables govern the `_big` outputs too — there is no separate mode for the big
pair. Forcing `github-hosted` sends the heavy legs to GitHub-hosted as well, which is where
CodeQL `c-cpp` has been killed mid-build.
| `RUNNER_LINUX_ARM` | JSON label array, e.g. `["self-hosted","linux","arm64"]` | The arm64 Linux row of `_build.yml` only — unaffected by `check-runners`. Falls back to the GitHub-hosted `ubuntu-24.04-arm` (free for public repos). |

`RUNNER_LINUX` / `RUNNER_WINDOWS` (the old static label-array variables) are retired —
the exact self-hosted labels (`self-hosted, Linux, X64, shared` /
`self-hosted, Windows, X64, shared`, plus the `big` variants) are now hardcoded inside
`_check-runners.yml`, since they must match what the `ci-runners` fleet actually registers
with. The `shared` label exists so an ordinary leg cannot be scheduled onto the big pair —
`runs-on` matches any runner whose labels are a superset and has no NOT operator.

### Repository secret

`ORG_RUNNERS_TOKEN` (optional) — an org-scoped PAT or GitHub App token with "Self-hosted
runners: read" on `iainchesworthlabs`, letting `check-runners` see the org-level fleet in
[iainchesworthlabs/ci-runners](https://github.com/iainchesworthlabs/ci-runners) rather than
just runners registered directly against this repo. Unset, that half of the check is simply
skipped.

Self-hosted jobs also run extra steps the hosted jobs skip — they clean the workspace, point vcpkg at a persistent `~/.cache/vcpkg`, and (on Windows) load the MSVC environment with the local `./.github/actions/setup-msvc-env` composite action (pure PowerShell; sources `vcvars64.bat` and exports the env delta to `$GITHUB_ENV`).

### Provisioning

Runner VM images (Packer templates, provisioning scripts) live in
[iainchesworthlabs/ci-runners](https://github.com/iainchesworthlabs/ci-runners), shared
across every repo in the org — not in this repo's `cicd/`.

The Linux image is hardened against OS-disk creep: Docker's `data-root` **and** containerd's `root` live on the dedicated `/data` disk, `~/.cache` and `~/.sonar` are symlinked into the size-capped `/data/cache`, `unattended-upgrades` is removed (background dpkg runs also raced CI's own `apt-get` calls), and the ephemeral supervisor's per-job reset additionally deletes superseded self-updated runner-agent versions and runs apt hygiene (`apt-get clean`, wipe `/var/lib/apt/lists`). See `cicd/packer/README.md` ("Disk layout & the pristine ephemeral model").

## Caching

### vcpkg binary cache

The `setup-vcpkg-cache` composite action restores the vcpkg binary cache. It is keyed by runner OS, not by job:

```text
vcpkg-${{ runner.os }}-<vcpkg-commit-hash>-<hashFiles(vcpkg.json, vcpkg-configuration.json, triplets, overlays)>
```

Because OS maps 1:1 to the triplet in use, jobs that share a triplet — `build-and-test`, CodeQL, and SonarCloud all use `x64-linux-gcc` — share one cache instead of keeping four disjoint copies. The action still accepts a `cache-key-prefix` input for backward compatibility, but it is **deprecated and ignored**: it no longer affects the binary cache key.

Self-hosted runners use a persistent on-disk `~/.cache/vcpkg/archives` instead of the `actions/cache` restore, set up by the inline "Setup vcpkg cache (self-hosted)" steps.

**The directory `actions/cache` saves and the one vcpkg reads must be the same.** `lukka/run-vcpkg` computes its own `<workspace>/<uuid>/vcpkg_cache` and exports it as `VCPKG_DEFAULT_BINARY_CACHE` when it finishes; left alone, every later step (the CMake configure that installs the packages) reads and writes there while `actions/cache` restores and saves `~/.cache/vcpkg/archives`. That is how the hosted Linux and macOS legs came to restore a ~200-byte cache and report `Restored 0 package(s)` on every run, rebuilding OpenSSL (4-6 min), libsodium and boost-log each time, while the self-hosted Windows leg (which does not use the action) restored 118 packages in 11 s. The action therefore passes `binaryCachePath` to run-vcpkg and fails the job if `VCPKG_DEFAULT_BINARY_CACHE` is ever not the cached directory. A healthy run logs `Restored N package(s) from <home>/.cache/vcpkg/archives` with N in the tens or hundreds.

### Compiler cache (ccache)

ccache is used inside the Docker builds (the in-Dockerfile cache mounts a `docker buildx` retry reuses) and is pre-installed on the self-hosted runner images (5 GB, compression enabled — see `cicd/packer/README.md`). The host-side CMake build steps in `_build.yml` rely on the vcpkg binary cache rather than a separate Actions-cached ccache.

### setup-cpp-toolchain behavior

The toolchain action installs only what each platform needs:

- **Linux:** installs the named compiler (`gcc-15` in CI) plus CMake and Ninja via `aminya/setup-cpp`.
- **Windows:** installs only CMake and Ninja; MSVC is assumed present (baked into the runner image).
- **macOS:** `brew install llvm cmake ninja` and prepends the Homebrew `llvm` to `PATH`, so the macOS row targets Clang 21 from Homebrew.

On self-hosted runners this action is skipped entirely — the toolchain is provisioned into the VM image.
