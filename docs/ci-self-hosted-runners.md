# Self-hosted CI runners

*For maintainers of the CI workflows.*

Some Linux and Windows jobs in `.github/workflows/` can use a self-hosted runner. A job uses one only
if it is available at that time. If not, the job uses a GitHub-hosted runner. For the shared runners,
"available" means *online and idle*. For the two `big` runners, it means only *online* (see
[The `big` pair](#the-big-pair-heavy-legs-only)).

The two macOS jobs and the arm64 job of
[`_build.yml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/.github/workflows/_build.yml)
always use GitHub-hosted runners. For the arm64 job, you can set a different runner with
`RUNNER_LINUX_ARM`.

This page describes how the CI of this repository uses the runners. The runners themselves (Packer
images and scripts) are in
[iainchesworthlabs/ci-runners](https://github.com/iainchesworthlabs/ci-runners). All the projects of the
`iainchesworthlabs` organization share them.

## How the decision gets made

[`_check-runners.yml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/.github/workflows/_check-runners.yml)
is a reusable workflow. It selects the runner labels for Linux and for Windows. These workflows call
it, as their `check-runners` job:

- `_build.yml` (and thus `build-and-test` in `ci.yml` and `build-packages` in `release.yml`)
- `ci.yml` (`e2e-ui`, `matter-bridge`, `docker-verify`)
- `release.yml` (`docker-publish`, `homeassistant-addon-publish`)
- `fuzzing.yml`
- `automated-codescanning.yml`.

They then use `needs.check-runners.outputs.linux_runner` and `windows_runner` (or the `_big` outputs) in
each `runs-on:` line, and in each `contains(..., 'self-hosted')` condition.

For each OS, the workflow does these checks in this order:

1. **Pull requests from a fork always use GitHub-hosted runners.** Code that we did not review must not
   run on our own machines. The runners are erased after each job, but this does not protect them
   *during* a job.
2. **Then it reads the mode.** The repository variables `RUNNER_LINUX_MODE` and `RUNNER_WINDOWS_MODE`
   can be `auto` (default), `self-hosted`, or `github-hosted`. With `self-hosted`, there is no check. If
   no runner is online, the job waits.
3. **`auto` looks for a runner** in two places. One result is sufficient:
   - **The runners of this repository**
     (`GET /repos/iainchesworthlabs/aqualink-automate/actions/runners`, with the `GITHUB_TOKEN` of the
     workflow). This list can be empty, because the runners belong to the organization.
   - **The runners of the organization** (`GET /orgs/iainchesworthlabs/actions/runners`). This needs the
     repository secret `ORG_RUNNERS_TOKEN`: a PAT or a GitHub App token for the organization, with
     "Self-hosted runners: read". Without the secret, the workflow does not do this check.

   The runner must be `online`, not `busy`, and have the labels `self-hosted` and `Linux` or `Windows`.
   The output is then `self-hosted, Linux, X64, shared` or `self-hosted, Windows, X64, shared`. The
   `shared` label keeps usual jobs off the `big` runners. The `_big` outputs use different conditions (see
   [below](#the-big-pair-heavy-legs-only)).

   If there is no result, or if the API call fails, the job uses `ubuntu-latest` or `windows-latest`. A
   failure of this check thus never stops CI.

The self-hosted runners are used only if the repository is in the "selected repositories" list of the
runner group, and if `ORG_RUNNERS_TOKEN` is available. If not, all jobs use GitHub-hosted runners.

If `auto` selects a GitHub-hosted runner, the check adds a `notice`, and a job summary with the title
"Runner routing fell back to GitHub-hosted". The summary gives the jobs and the probable cause. There is
no message for the `github-hosted` mode, or for pull requests from a fork.

**Dependabot pull requests frequently cause this.** GitHub does not give the usual Actions secrets to
them, but only the *Dependabot* secrets. `ORG_RUNNERS_TOKEN` is thus empty, and the jobs use
GitHub-hosted runners. To use the self-hosted runners, add the same token in Settings → Secrets and
variables → Dependabot. The MQTT reconnect tests have sufficient time to pass on the smaller hosted
runner.

## The `big` pair (heavy legs only)

Two runners are larger than the others. They have the label `big`, and are in the runner group
`Labs CI Big Runners`, which only this repository can use:

| Runner | vCPU | RAM | Data disk | Labels |
|---|---|---|---|---|
| `tf-gh-big-linux-runner-01` | 8 | 32 GB | `/data` 48 GB | `self-hosted, Linux, X64, big` |
| `tf-gh-big-windows-runner-01` | 8 | 24 GB | `D:` 48 GB | `self-hosted, X64, Windows, big` |

The largest jobs used all the memory or the disk of the shared runners (12 GB and 16 GB). For these
jobs, `_check-runners.yml` has the outputs `linux_runner_big` and `windows_runner_big`. The checks are the
same as for the other outputs, with two differences:

- **The runner must have the `big` label.** The check and the `runs-on` labels must agree. If the check
  finds a *shared* runner, the job waits for a runner that is possibly not there.
- **The runner must be `online`, but it *can* be busy.** There is only *one* big runner for each OS. If
  it is busy, the job waits for it, because these jobs can fail on a GitHub-hosted runner.

### Which legs go there, and why not all of them

Three jobs use the `big` runners:

| Job | Output | Reason |
|---|---|---|
| `CodeScanning_CodeQL (c-cpp)` | `linux_runner_big` | It cannot complete on a GitHub-hosted runner. It stopped two times during the build: after 108 min (`exit 143`, object 721 of 762), and after 2 h 33 min. The cause was a lack of resources, so a new attempt does not help. |
| `CodeScanning_MSVCCodeAnalysis` | `windows_runner_big` | It was the longest job in CI (approximately 140 min), and it filled the 16 GB `D:` disk of the shared runners. Its analysis now runs in parallel, and a run on 2026-12-05 took approximately 80 min (see [ci-cd.md](ci-cd.md#msvc-code-analysis-driver)). |
| `Build & Test / Windows MSVC` | `windows_runner_big` | The build does not always fit on the 16 GB `D:` disk. On 2026-08-31, the build tree was 10.1 GB and 3.6 GB was free. On 2026-08-30, the job failed with `fatal error C1085 ... No space left on device`. |

Most of the disk space for the Windows build is for LTCG. `INTERPROCEDURAL_OPTIMIZATION_RELEASE` sets
`/GL` for `libaqualink-{automate,jandy,pentair}`. These three targets use 4.5 GB for `.obj` files and
4.7 GB for `.lib` files. The PDB files use 0.35 GB, and `vcpkg_installed` uses 0.65 GB.

> **The Windows `big` runner has two jobs, and this can cause delays.** `Build & Test / Windows MSVC`
> can wait for `CodeScanning_MSVCCodeAnalysis`, because the check accepts a busy runner. If the delay
> becomes a problem, there are two solutions:
>
> - Set `ENABLE_IPO=OFF` for the CI configure (the option is in the root `CMakeLists.txt`). This saves
>   approximately 9 GB, and the job can use a shared runner again. But the pull request CI then does not
>   test the LTCG build.
> - Add a second big Windows runner (see below).

All other jobs use the shared runners. This is intentional. There is only one big machine for each OS, so
the jobs on it run one after the other:

| | Linux | Windows |
|---|---|---|
| Sum of the large jobs (times on GitHub-hosted runners) | 212 min | 221 min |
| All of them on one big runner, if it is 1.5 to 2 times faster | 106–141 min | 111–126 min |
| Longest job, if the jobs run in parallel | ~108 min | ~140 min |
| **Only the longest job on `big`, the others in parallel** | **~54–72 min** | **~80 min** |

To move all the jobs gives no advantage. To move only the longest job decreases the total time.

The table includes only the *scanning* jobs. On Windows, `Build & Test / Windows MSVC` also uses the big
runner now, so the real time there is longer.

To add a second big runner, change `big_linux_runner_count` or `big_windows_runner_count` in the
`terraform.tfvars` of `ci-runners`. Before you do this, make sure that the host has sufficient capacity.
`esxi-00` has no free CPU under load. Then calculate this table again before you move more jobs.

> The value "1.5 to 2 times faster" is an *assumption* from the hardware (8 vCPU and 32 GB, compared with
> approximately 4 vCPU and 16 GB). It was not measured. Measure it first.

### Two known sharp edges

- **Corrected in `ci-runners`: usual jobs could use a `big` runner.** The big runners also have the labels
  `self-hosted, Linux, X64`. The shared runners now have the label `shared`, and the usual outputs
  require it.
- **Nothing deletes old files from the vcpkg cache.** The `Clean workspace` step in `_build.yml` does
  `rm -rf build install`, but does not change `deps/vcpkg`. The directories `buildtrees`, `downloads`, and
  `packages` thus become larger (6.2 GB when measured, with approximately 1.0 GB for OpenSSL and 425 MB
  for `boost-test`). This filled the disks of the shared runners. The 48 GB disk of the big runners gives
  more time, but does not solve the problem.

## Why the check, not a static switch

Before, the repository variables `RUNNER_LINUX` and `RUNNER_WINDOWS` contained the runner labels. They
showed only that a runner was *configured*, and not that it was *available*. All the projects of the
organization share the runners, so a job could wait for the job of a different project. The check
prevents this. These two variables are not used now. The `_MODE` variables and `RUNNER_LINUX_ARM` are
still in use, because there is no self-hosted arm64 runner.

## Provisioning

The Packer templates and the scripts are in
[iainchesworthlabs/ci-runners](https://github.com/iainchesworthlabs/ci-runners), and not in the `cicd/`
directory of this repository.
