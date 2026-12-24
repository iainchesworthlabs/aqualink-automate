# Adoption of icl-common-infra

*For maintainers. A dated snapshot (2026-12-24) of where this repository stands against the C++23 project standard, `docs/standard.md` in [icl-common-infra](https://github.com/iainchesworthlabs/icl-common-infra) at v0.1.49.*

This repository is older than the standard and is adopted in steps, one pull request each. Update the tables when a step lands.

## Adopted

| Part | Where |
|---|---|
| Branch names, commit and pull request text, pinned actions, changelog fragments | `policy` job of `ci.yml`, `.github/branch-prefixes.txt`, `changelog.d/`. The `branch-name` job keeps this repository's own prefixes, so `feature`, `bugfix` and `agent` are not accepted |
| Workflow analysis (zizmor) with no medium or high findings | `zizmor` job of `ci.yml` |
| Dependency review | `dependency-scan` job of `ci.yml` |
| Required-check aggregator | `ci-status` job of `ci.yml` |
| Actions cache pruning | `cache-prune.yml` |
| Dependabot cooldown, and major action updates apart | `.github/dependabot.yml` |
| Compilers | `.github/toolchain-versions.json` pins GCC 16, Clang 23 and MSVC 14.51; `setup-cpp-toolchain` and the MSVC steps use `setup-gcc`, `setup-llvm` and `setup-msvc-env`. The Dockerfile repeats the GCC pin and keeps Clang 21 from the Ubuntu archive |
| Preprocessor rule | `check_no_preprocessor.py` in the `policy` job, with `tools/preprocessor-baseline.json` and `tools/preprocessor-exclude.txt`. No conditions on the OS, compiler or architecture remain. `scripts/check-os-macros.ps1` stays as a required check |
| Failure reports | `report-failures` job of `automated-codescanning.yml` and `report-failure` job of `fuzzing.yml`, scheduled runs only |
| Local checks and pin updates | `tools/ci/precheck.py`, `tools/ci/repin.py` |

## Remaining steps

| Step | Today | Standard | Needs the owner |
|---|---|---|---|
| Release compiler | The Linux packages build with GCC 15 in `gcc:15-bookworm`, for glibc 2.36 (Raspberry Pi OS Bookworm). No `gcc:16` image has that base | GCC 16 | Yes: keep Bookworm support, or move the baseline to Trixie (glibc 2.41) |
| vcpkg | `deps/vcpkg` submodule | `builtin-baseline` in `vcpkg.json`, `setup-vcpkg`, `IclVcpkgRoot.cmake` | No |
| CMake modules | Own hardening, sanitizer and coverage modules | `cmake/icl`, kept in step by `sync_cmake.py` | No |
| Licensing | `LICENSE.txt` | SPDX lines in each source file, `REUSE.toml`, `reuse lint` | No |
| Nightly analysis | `automated-codescanning.yml` | Shared `codeql.yml` | No |
| Dependabot auto-merge | `dependabot-auto-merge.yml` with the Actions token | Shared workflow | `MERGE_QUEUE_TOKEN` as a Dependabot secret |
| Release | `release.yml` | `release-publish.yml`, a `release` environment with approval | Release bot secrets, the environment |
| Branch model | `main` is the default branch; `develop` is merged into it for a release | `develop` is the default branch with a merge queue; the release bot moves `main` to the tag | Rulesets and settings, applied with `admin/apply.sh` |

The branch model comes last. Scheduled workflows run from the default branch, and `auto-tag.yml`, `suggest-version.yml`, `docs.yml` and the "cut from main" guard of `release.yml` depend on the current model.
