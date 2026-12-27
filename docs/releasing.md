# Releasing Aqualink Automate

*For maintainers who create releases. To build from source, see [INSTALL.md](INSTALL.md). For the workflows, see [docs/ci-cd.md](ci-cd.md). For the original plan, see [docs/design/cicd-redesign.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/docs/design/cicd-redesign.md).*

## Version scheme

This project uses [Semantic Versioning 2.0.0](https://semver.org/):

```
<MAJOR>.<MINOR>.<PATCH>[-<prerelease>]
```

- **MAJOR** — API or protocol changes that are not compatible with earlier versions
- **MINOR** — new features that are compatible
- **PATCH** — bug fixes that are compatible

### Prerelease labels

A prerelease version has the suffix `<label>.<N>`:

| Label    | Purpose                              | Example        |
|----------|--------------------------------------|----------------|
| `alpha`  | Early development, not stable        | `1.0.0-alpha.1`|
| `beta`   | All features are there, tests continue| `1.0.0-beta.2` |
| `rc`     | Release candidate, last tests        | `1.0.0-rc.1`   |

The release workflow accepts only tags with the format `v<M>.<M>.<P>[-(alpha|beta|rc).<N>]`.

## Version source of truth

- **Builds in CI:** `cmake/GitVersionDerivation.cmake` gets the version from the git tags. The tag `v1.0.0` gives the version `1.0.0`. The tag `v1.0.0-beta.2` gives the version `1.0.0` with the prerelease `beta.2`.
- **Local builds without tags:** the version is `0.0.0-dev`, which shows that this is not a release.
- **CMake `project()`:** this gets only `M.M.P`, because CMake does not support a prerelease in `VERSION`. `PROJECT_VERSION_FULL` has the full version.

## Repository configuration

### Docker Hub credentials (optional but recommended)

The `runtime` and `ci` Docker images use `ubuntu:26.04` and `node:24-bookworm-slim` from Docker Hub. Docker Hub has a limit on downloads without a login for each IP address. This can cause failures in CI, mainly on **self-hosted runners**, where many jobs use one IP address.

These secrets are **optional**. With them, the workflows sign in to Docker Hub and get a higher limit:

| Secret              | Value                                                                 |
|---------------------|-----------------------------------------------------------------------|
| `DOCKERHUB_USERNAME`| The username of a Docker Hub account                                  |
| `DOCKERHUB_TOKEN`   | An **access token** of that account (Account Settings → Personal access tokens). The scope `Public Repo Read-only` is sufficient. |

The `docker-publish` job (release) and the `docker-verify` job (CI) sign in **only if the two secrets are there** (`if: env.DOCKERHUB_USERNAME != ''`). Without them, for example in a fork, the jobs download without a login.

The Docker build steps also try again after a failure, with a **maximum of 3 attempts** (`nick-fields/retry`). One download timeout thus does not stop the release. The next attempt uses the BuildKit layer cache and downloads only the missing layer.

> **Self-hosted runners:** if there are many builds, you can also set up a [registry mirror](https://docs.docker.com/docker-hub/image-library/mirror/) on the runner host. Set `registry-mirrors` in `/etc/docker/daemon.json` and in the BuildKit configuration. This is a setting of the host, and not of the workflows.

## Pre-release checklist

Before you create a release, do these steps:

1. Make sure that all the necessary changes are in `develop`.
2. Create one branch from `develop` with the name `chore/release-<version>`, with hyphens and no dots (for example `chore/release-0-19-0-beta-1`). Do steps 3 to 9 on this branch. Then open one pull request into `develop` with the `no-changelog` label. The **Policy** check reads the labels when the run starts, and a label that comes a second after the pull request is too late. So open the pull request, set the label, and only then push the last commit of the branch.
3. Make sure that the example configurations in `examples/` are correct.
4. Make the changelog, with a checkout of `icl-common-infra` in the same parent directory. The command below moves the fragments from `changelog.d/` into a new section of `CHANGELOG.md`.

   ```bash
   python3 ../icl-common-infra/scripts/changelog_tool.py assemble --version X.Y.Z --date YYYY-MM-DD
   ```
5. Read the new section of [CHANGELOG.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md) and the titles of the pull requests. The release notes use them. The `github-release` job makes the first version of the notes with `gh release create --generate-notes`. This is **only a draft**. You must write the final notes after the release (see [Post-release](#post-release)).
6. Do a local build, and examine the version: `./aqualink-automate --version`.
7. Select the version. The `Suggest Version` workflow adds a comment with a **suggested tag** to the pull request of the release branch. The workflow uses `scripts/next-version.sh`, which reads the Conventional Commits and applies the rules below. You can also run this script locally (options: `--markdown`, `--tag`). The comment is only a suggestion. The workflow creates no tag.

   | Change with the largest effect | New version (while 0.x) |
   |-----------------------|------------------|
   | `feat`, or a breaking change (`type!:` / `BREAKING CHANGE:`) | MINOR (`0.3.x` → `0.4.0`) |
   | `fix`, `perf` | PATCH (`0.3.0` → `0.3.1`) |
   | `docs`, `ci`, `chore`, `refactor`, `test`, `style`, `build` | These do not require a release |

   During a prerelease, increase the counter (`-beta.N` → `-beta.N+1`) for all changes. The script can show that a **new** minor version is possible, but you make that decision. `1.0.0` is for the first stable release. Until then, a breaking change increases the minor version.

8. Set the version of the [Home Assistant add-on](homeassistant-addon.md) to the version of the tag, **before you create the tag**. Use `edge` for a prerelease and `stable` for a `M.M.P` version:

   ```powershell
   ./scripts/sync-homeassistant-addon-version.ps1 -Channel <edge|stable> -Version <version>
   ```

   If the version in `config.yaml` of that channel is not the same as the tag, the `resolve-version` job fails before the builds. You must then delete the tag and create it again.
9. Add a `## <version>` heading to `CHANGELOG.md` of the add-on. The `resolve-version` job also examines this heading (same script, `-Check` mode), because the Supervisor shows this text in its update window. The [`aqualink-automate-edge/`](homeassistant-addon.md) folder is a copy of `aqualink-automate/`. Thus, write the text in the **stable** add-on, and then run `scripts/gen-homeassistant-edge-addon.ps1`. The script keeps the version of each channel. `sync-homeassistant-addon-version.ps1 -Channel edge` also sets the version of the Matter bridge add-on (`aqualink-matter-edge/`), and the check fails if the two versions are different.

### Run the test suites by label

Each test suite has a CTest label (`unit`, `integration`, `perf`). Use the label to select the tests:

```bash
ctest --preset test-windows-msvc-debug -L unit          # fast suite
ctest --preset test-windows-msvc-debug -L integration   # slower suite that replays fixtures
ctest --preset test-windows-msvc-debug -L perf          # smoke test of the benchmarks (no useful times)
```

`ctest --preset` accepts only a **test** preset. Use the preset with the same name as your configure preset, but with `test-` as an alternative to `config-` (see [INSTALL.md](INSTALL.md)). To run all the suites, do not use `-L`.

## How main moves

`main` is the last released commit. After a release, or a prerelease, the `promote-main` job of `release.yml` moves `main` forward to the tag. Do not merge or push to `main`. The ruleset `main-release-only` prevents it.

`resolve-version` rejects a commit if it is not in `develop`, or if `main` is not in its history. A dry run does not have these limits.

## Option A: tag-based release

This is the usual method. When you push a `v*` tag, the release workflow starts automatically. Create the tag on the merge commit of the release pull request in `develop`.

```bash
# Get the latest develop
git checkout develop
git pull origin develop

# Create the tag and push it
git tag v1.0.0
git push origin v1.0.0
```

For a prerelease:

```bash
git tag v1.0.0-beta.1
git push origin v1.0.0-beta.1
```

To monitor the release, open **Actions > Release** in GitHub.

### Approve the release

A release does not build or publish until an owner approves it. GitHub sends an email to the owner. To approve the release, open the workflow run, select **Review deployments**, then `release`, and then **Approve and deploy**. One approval is sufficient for the full run, and you can approve a release that you started. A dry run does not require approval.

If you reject a prerelease, the workflow deletes its tag. If nobody answers in 30 days, the run fails.

## Option B: manual dispatch

You can also start a release in GitHub Actions. Use this method for a specific commit, or for a test. The commit must already be in `develop`. This method does not publish the guides on the site (see [Docs site](ci-cd.md#docs-site-docsyml)).

1. Open **Actions > Release > Run workflow**.
2. Set the inputs:
   - **version**: for example, `v1.0.0` or `v1.0.0-rc.1`.
   - **prerelease**: select this for a prerelease. The workflow also detects this from the suffix.
   - **dry_run**: select this to build the packages without a GitHub release.

Do not create the tag before you start. If the tag already exists, the `resolve-version` job fails immediately. The `github-release` job creates the tag **at the end**, after all the builds, the packages, and the Docker images are successful. If the workflow fails, there is no tag. You can thus correct the problem and start the same version again.

## Dry run

A dry run builds the packages on all platforms, but does not create a GitHub release or publish Docker images. Use it to examine the packages before a release. You can do a dry run from `develop`.

1. Open **Actions > Release > Run workflow**.
2. Type the version.
3. Select **dry_run**.
4. Download the packages from the workflow run, and examine them.

## Post-release

After the release, do these steps:

1. **Write the release notes (required).** The automatic text is only a draft. Write the notes for users, in the same format as the earlier releases. Use an earlier release as an example (`gh release view v0.2.0-beta.1 --json body --jq .body`), and the related `## [x.y.z]` section of [CHANGELOG.md](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/CHANGELOG.md). Use this **sequence**:
   1. The heading `## What's Changed since v<prev>` (for the first release: `## What's Changed`).
   2. A **summary** of the release in one line.
   3. The changes in `###` sections, one for each subsystem (for example *Trends*, *Web UI*), or *Added* / *Changed* / *Fixed*. Each item starts with **bold text**, and tells the user what changed. For a short release, one list without sections is sufficient.
   4. An `## Artifacts` section. It has the table "Self-contained, SHA-512-summed" (Linux / Windows / macOS / Docker, with the image tag `ghcr.io/<owner>/aqualink-automate:<version>`). After the table, it has the line about `aqualink-automate --help` and [INSTALL.md](INSTALL.md).
   5. The link `**Full Changelog**: …/compare/v<prev>...v<this>` from the automatic text (not for the first release).
   6. For a prerelease, a `> **Pre-release.**` note at the end with the limits (for example, the Pentair decoding that is not verified).

   Then set the text:

   ```bash
   gh release edit vX.Y.Z[-beta.N] --notes-file notes.md
   ```

2. Make sure that the GitHub release has all the files.
3. Make sure that the Docker images are in GHCR.
4. Read the notes on the release page, and correct them if necessary.

## Release artifacts

Each release includes:

| Platform | Packages                     |
|----------|------------------------------|
| Linux (amd64) | `.tgz`, `.deb`, `.rpm`  |
| Linux (arm64) | `.tgz`, `.deb`, `.rpm`  |
| Windows  | `.zip`, `.exe` (NSIS)        |
| macOS    | `.tgz`, `.dmg`               |

A release also has these files:

- **Checksums:** a `.sha512` file for each package (`CPACK_PACKAGE_CHECKSUM SHA512`), and one `SHA512SUMS` file for all of them. The `.deb` names in them have a `.` where the package version has a `~`, because GitHub changes the name of the uploaded file.
- **GPG signatures:** an `.asc` file for each package, a signed `SHA512SUMS.asc`, and the public key `aqualink-automate-signing-key.asc`. The key is `REPO_GPG_PRIVATE_KEY`, the same as for the APT and DNF repositories. Without this secret, there are no signatures.
- **Build provenance:** SLSA provenance (Sigstore/OIDC) for each package and the Docker image. It proves that the release workflow of this repository made them from this commit. See [Verifying a download](#verifying-a-download).
- **SBOM:** an SPDX SBOM for the packages and one for the Docker image, each with a signed attestation. The SBOM of the image is also in GHCR.
- **Runtime libraries:** each package contains the shared libraries from vcpkg, in a private directory. You do not have to install other dependencies.
- **Example configurations:** each package contains the `examples/*.conf` files.
- **Home Assistant companion package:** `aqualink-automate-homeassistant-companion-<version>.zip` has the dashboard, the blueprints, and the helpers package from `homeassistant/companion/`, and a `VERSION` file. It does not have the CI tests. It has a signature and an attestation, the same as the packages. See [Home Assistant companion package](homeassistant-companion.md).
- **Photo frame panel:** `aqualink-automate-panel-p156w-<version>.img.xz` (the SD card), `.upd` (an upgrade with the signature of the panel key), and `-packages.txt` (the Debian packages and their source versions). A release has them only if the secret `PANEL_SIGNING_KEY` is set. See [Photo frame wall panel](photo-frame-panel.md) and [Photo frame panel in CI](ci-cd.md#photo-frame-panel-photo-frame-panelyml).
- **Docker image:** `ghcr.io/<owner>/aqualink-automate`, with these tags:

  | Tag | Example | When | Can change |
  |-----|---------|------|------------|
  | `<version>` | `0.3.0-beta.1` | each release | no |
  | `sha-<commit>` | `sha-90202d6` | each release | no |
  | `<major>.<minor>` | `0.3` | **stable only** | yes |
  | `latest` | `latest` | **stable only** | yes |
  | `edge` | `edge` | **prerelease only** | yes |

  `:latest` is the newest **stable** release, and `:edge` is the newest **prerelease**. Set one of them in your compose file (`image: ghcr.io/<owner>/aqualink-automate:edge`). To get a new release, run `docker compose pull`, because Docker keeps the old image for a tag.

CPack makes these packages with the `pack-*` presets. Only the **Release** configure presets (without `-debug` or `-coverage`) have a `pack-*` preset, for example `config-linux-gcc` → `pack-linux-gcc`. See [INSTALL.md](INSTALL.md).

One tag of the Docker image is for `linux/amd64` and `linux/arm64`. A Raspberry Pi thus gets the arm64 image automatically.

## Verifying a download

Each release file has two separate proofs of its origin. A user can thus make sure that a
download is from this project, and that no person changed it. For the user procedure, see
[SECURITY.md > Verifying build authenticity](SECURITY.md#verifying-build-authenticity).

- **Build provenance (always there).** The workflow makes it with Sigstore and its GitHub
  OIDC identity, so there is no private key. To examine it, use the GitHub CLI:

  ```bash
  # A downloaded package
  gh attestation verify aqualink-automate_<version>_amd64.deb \
    --repo iainchesworthlabs/aqualink-automate

  # The container image (by tag or digest)
  gh attestation verify oci://ghcr.io/iainchesworthlabs/aqualink-automate:<version> \
    --repo iainchesworthlabs/aqualink-automate
  ```

  If the file is correct, the command shows the workflow, the commit, and the repository.

- **GPG signature (only with `REPO_GPG_PRIVATE_KEY`).** Import the public key one time.
  Then examine the checksum file, or one package:

  ```bash
  gpg --import aqualink-automate-signing-key.asc
  gpg --verify SHA512SUMS.asc SHA512SUMS && sha512sum -c SHA512SUMS
  # or one file:
  gpg --verify aqualink-automate_<version>_amd64.deb.asc aqualink-automate_<version>_amd64.deb
  ```

The provenance proves that the file is from *this repository and build*. The GPG signature
proves that it is from *the owner of the key*.

## Package repositories (APT + DNF)

For each release, `.github/workflows/publish-repos.yml` publishes signed **APT** (reprepro)
and **DNF** (createrepo_c) repositories to the `gh-pages` branch. Users can then install the
app and get updates with their package manager (see [INSTALL.md](INSTALL.md)). Without the
signing key, the workflow **does nothing**.

Set it up one time:

1. **Make a signing key** (without a passphrase, CI is easier):
   ```bash
   gpg --batch --quick-generate-key "Aqualink Automate <you@example.com>" rsa4096 sign never
   gpg --armor --export-secret-keys "Aqualink Automate" > aqualink-repo-private.asc
   ```
2. **Add the secret** `REPO_GPG_PRIVATE_KEY` (Settings → Secrets → Actions) with the
   contents of `aqualink-repo-private.asc`. If the key has a passphrase, also add
   `REPO_GPG_PASSPHRASE`. Then delete the local file with the private key.
3. **Enable GitHub Pages** (Settings → Pages) for the `gh-pages` branch. The first
   publication creates this branch. The URL of the repositories is
   `https://<owner>.github.io/aqualink-automate/`. The documentation is not there (see
   [Docs site](ci-cd.md#docs-site-docsyml)).

To publish an existing release again, start the workflow manually with its tag
(`workflow_dispatch`). The repositories keep the newest five versions. Older versions stay on
the [releases page](https://github.com/iainchesworthlabs/aqualink-automate/releases). The job
removes a package only if its GitHub release has it.

```bash
gh workflow run publish-repos.yml -f tag=v0.17.0-beta.2
# use the workflow file of a branch that is not in develop yet:
gh workflow run publish-repos.yml --ref ci/<fix-branch> -f tag=v0.17.0-beta.2
# dry run: sign, build and examine with the real gh-pages branch, but push nothing:
gh workflow run publish-repos.yml -f tag=v0.17.0-beta.2 -f dry_run=true
```

Do a dry run before each release, and after each change of the runner image (`ubuntu-latest`).
The signing tools do not operate at other times, so a dry run finds problems before the day
of the release.

If the `publish-repos` job fails during a release, the GitHub release, the Docker image, and
the Home Assistant add-on are already published, and there is **no** effect on them. Do not
move the tag or create it again. Correct the workflow, and then publish the repositories for
the same tag with the command above.

The job adds signatures only to its own copies of the `.rpm` files. It never changes the files
of the GitHub release, which have separate `.asc` signatures and build provenance. Only the
files in `rpm/` on the `gh-pages` branch have a signature in the RPM.

## Troubleshooting

### Version shows `0.0.0-dev` in CI

`git describe` cannot find the tags. Make sure that the checkout step has `fetch-depth: 0`.

### Version shows `0.0.0-dev` locally

There is no `v*` tag in the history of HEAD. Get the tags, or create one:

```bash
git fetch --tags
git describe --tags --match "v*" --always HEAD
```

### `git describe` returns unexpected results

Make sure that the tags have the format `v<M>.<M>.<P>`. You can use lightweight tags and annotated tags.

### Package filename doesn't include prerelease

The file name has the prerelease suffix only if `PROJECT_VERSION_PRERELEASE` has a value. Make sure that the tag has a prerelease suffix (for example `v1.0.0-beta.1`).

### Release fails because the commit is not on develop

The `resolve-version` job rejects a commit that is not in `origin/develop`, unless you do a dry run. Merge your changes into `develop` first, and then create the tag. To test the workflow from a different branch, do a dry run.

### Release fails because the commit does not contain main

`main` can only move forward. Thus, the job rejects a commit that is older than the last release. If `main` has a commit that is not in `develop`, merge `main` into `develop` through a pull request, and tag the new commit.

### promote-main fails

The release is already published, and there is no effect on it. But Home Assistant does not find the new version of the add-on. Correct the problem, for example a missing `RELEASE_BOT_PRIVATE_KEY` secret. Then select **Re-run failed jobs** in the workflow run.

### Docker build fails pulling a base image (rate limit or CDN timeout)

`docker-publish` (release) or `docker-verify` (CI) fails when it downloads `ubuntu:26.04` or `node:24-bookworm-slim`. Typical errors are `toomanyrequests: ... rate limit` and `dial tcp ...(production.cloudfront.docker.com): i/o timeout`.

- The build steps make 3 attempts, so one timeout is usually not a problem. See if a later attempt was successful.
- For `toomanyrequests` errors, set the secrets `DOCKERHUB_USERNAME` and `DOCKERHUB_TOKEN` (see [Docker Hub credentials](#docker-hub-credentials-optional-but-recommended)).
- For self-hosted runners, you can use a registry mirror (see the same section).

### Manual dispatch tag already exists

If the tag already exists, the `resolve-version` job rejects a manual start. Delete the tag, and then start the workflow again:

```bash
git push origin :refs/tags/v1.0.0-beta.1
git tag -d v1.0.0-beta.1
```
