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
| Branch model (2026-12-25): `develop` as the default branch, merge queue, release bot moves `main` | `.github/rulesets/`, `.github/repo-settings.json`, `ci.yml`, `release.yml`. The settings are in effect since 2026-12-25 (see the switch below) |
| Local checks and pin updates | `tools/ci/precheck.py`, `tools/ci/repin.py` |

## Remaining steps

| Step | Today | Standard | Needs the owner |
|---|---|---|---|
| Release compiler | The Linux packages build with GCC 15 in `gcc:15-bookworm`, for glibc 2.36 (Raspberry Pi OS Bookworm). No `gcc:16` image has that base | GCC 16 | Yes: keep Bookworm support, or move the baseline to Trixie (glibc 2.41) |
| vcpkg | `deps/vcpkg` submodule | `builtin-baseline` in `vcpkg.json`, `setup-vcpkg`, `IclVcpkgRoot.cmake` | No |
| CMake modules | Own hardening, sanitizer and coverage modules | `cmake/icl`, kept in step by `sync_cmake.py` | No |
| Licensing | `LICENSE.txt` | SPDX lines in each source file, `REUSE.toml`, `reuse lint` | No |
| Nightly analysis | `automated-codescanning.yml` | Shared `codeql.yml` | No |
| Dependabot auto-merge | `dependabot-auto-merge.yml`, ready for the token | Shared workflow | `MERGE_QUEUE_TOKEN` as a Dependabot secret |
| Release | `release.yml`, with the `release` environment and approval | `release-publish.yml` | No |

vcpkg comes in its own pull request. `setup-vcpkg` of the standard saves its caches only from the default branch, which is `develop` now. It also changes each build path (presets, Dockerfile, code scanning and the self-hosted cache), and a failure would be hard to separate from a failure of the merge queue.

## Differences from the standard's branch model

| Part | Standard | Here | Reason |
|---|---|---|---|
| Merge method | Squash, linear history | Merge commit | One pull request is often an integration branch with several changes. The merge commit also lets the queue reuse the pull request run |
| Queue size | Tests 4 at a time | Tests 1 at a time | Few runners, and few pull requests |
| Reuse of results | `find-proof`, with a `plan.json` of groups | `tools/ci/plan_ci.py`, equal files only | One group is sufficient here, and no proof artifact is necessary |
| `main` moves | Final releases only | Prereleases too | The project publishes betas, and Home Assistant reads the Edge add-on from `main` |
| Tags | Only the bot and the owners create `v*` tags | Tags can be created and deleted, but not moved | `release.yml` creates the tag of a manual release, and deletes the tag of a failed prerelease, with the Actions token |
| Approval | Each release waits for an owner | The same, before the builds (chosen by the owner, 2026-12-25) | It replaces the review that the old protection of `main` required. Merges into `develop` require no review |
| Branch names | Ruleset | `Branch Name` job | The repository keeps its own prefixes |

## Cost in CI runs

Measured on 2026-12-25. One full run uses approximately 270 minutes of runner time, and takes 65 to 100 minutes.

| | Before | With the queue |
|---|---|---|
| Pull request that contains the newest `develop` | 2 full runs (pull request, push) | 1 |
| Pull request that is behind `develop` | 2 | 2 (pull request, queue) |
| Pull request that changes vcpkg dependencies | 2 | 1 more than above, to save the caches |
| Release | 2 more (promotion pull request, push to `main`) | 0 more |
| Each week | 0 | 1 |
| Nightly code scanning | 2 branches | 1 branch |

`plan_ci.py`, run against the last six merges into `develop` that changed code, finds a usable pull request run for four of them.

## Switch to the branch model

**Done on 2026-12-25 and 2026-12-26.** The rules and the `release` environment came into effect after 0.18.0-beta.3. 0.18.0-beta.4 was the first release that waited for the owner, and the bot moved `main` to it. The merge queue came last, after the browser tests got a fixed runner image. The steps stay here for reference.

Do these steps in this sequence, after the release of the second beta of 0.18.0. Until step 3, the old rules apply. An owner of the repository must do steps 3 to 5, with a checkout of `icl-common-infra` at v0.1.49 in the same parent directory.

1. Make sure that no release is in progress, and that `develop` was promoted to `main` for that beta.
2. Combine the branch with these changes, `origin/main`, and the newest `develop` in one pull request into `develop`, and merge it with a merge commit. Then make sure that `main` is in the history of `develop`. If it is not, the next release stops at `resolve-version`:

   ```bash
   git fetch origin && git merge-base --is-ancestor origin/main origin/develop && echo ready
   ```
3. Look at the changes, and then apply them. Do not run `apply.sh` without `--only`. Its `pages` part would stop the APT and DNF repositories on `gh-pages`.

   ```bash
   export RELEASE_BOT_APP_ID=5426061 OWNER_USER=iainchesworth
   ../icl-common-infra/admin/apply.sh --repo iainchesworthlabs/aqualink-automate --only settings,rulesets,environments
   ../icl-common-infra/admin/apply.sh --repo iainchesworthlabs/aqualink-automate --only settings,rulesets,environments --apply
   ```
   The environment `release` must have its reviewer before the next release. If it does not, GitHub makes the environment without a reviewer, and the release does not wait.

4. Delete the old protection rules. The rule of `main` requires a review and checks, so the release bot could not move the branch:

   ```bash
   gh api -X DELETE repos/iainchesworthlabs/aqualink-automate/branches/main/protection
   gh api -X DELETE repos/iainchesworthlabs/aqualink-automate/branches/develop/protection
   ```
5. Make sure that the default branch is `develop`, and that the list has the rulesets `develop-protection`, `merge-queue-develop`, `main-release-only`, `tags` and `site-publish-only`. The last command must show the login of the owner:

   ```bash
   gh api repos/iainchesworthlabs/aqualink-automate --jq .default_branch
   gh api repos/iainchesworthlabs/aqualink-automate/rulesets --jq '.[].name'
   gh api repos/iainchesworthlabs/aqualink-automate/environments/release --jq '.protection_rules[].reviewers[]?.reviewer.login'
   ```
6. Put a small pull request in the queue. Its queue run must show **CI Status**, and the push to `develop` must not build.
7. At the next release, make sure that `promote-main` moves `main`, and that Home Assistant offers the new Edge version.

**To go back:** set the default branch to `main`, disable the four new rulesets, and add branch protection again. The old values were: required checks "Branch Name" and "CI Status" on the two branches, and for `main` also one review and an up-to-date branch. Then revert the pull request of step 2.

**No change is necessary for these:**

- **Existing Home Assistant installations.** The Supervisor continues to use the branch that it cloned, which is `main`. New installations use the address with `#main`.
- **SonarCloud.** Its main branch stays `main`, because SonarCloud cannot change it without the loss of the history. It analyses `develop` as a long-lived branch, and the badges in the README show that branch. The results of `main` there stop at the last scan.
- **The site.** `release.yml` and `publish-site.yml` move the branch `site`, and do not use `main`.
- **Links to `blob/main`.** They show the released files.
