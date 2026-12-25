# Contributing to Aqualink Automate

*For contributors who send pull requests. This guide gives the branches, the commit format, and the checks to do before you push. To build from source, see [INSTALL.md](INSTALL.md).*

- [Git workflow](#git-workflow)
- [Submitting a pull request](#submitting-a-pull-request)
- [Changelog fragments](#changelog-fragments)
- [Merging](#merging)
- [Commit message format](#commit-message-format)
- [Allowed types and scopes](#allowed-types-and-scopes)
- [No attribution trailers](#no-attribution-trailers)
- [Commit identity](#commit-identity)
- [Release tagging](#release-tagging)
- [Building and testing before you push](#building-and-testing-before-you-push)
- [Keeping documentation in sync](#keeping-documentation-in-sync)
- [Contributing translations](#contributing-translations)

**Security:** do not report security vulnerabilities in public issues or pull requests. Use the private procedure in [SECURITY.md](SECURITY.md).

This repository has no template for pull requests or issues. Use this guide as an alternative.

## Git workflow

The repository has two primary branches:

| Branch    | Purpose                                                    |
|-----------|-----------------------------------------------------------|
| `main`    | Production. Contains only released code with a tag.        |
| `develop` | Integration. All changes other than hotfixes merge here first. |

For a release, we merge `develop` into `main` and create a tag on `main` (see [Release tagging](#release-tagging)).

### Branch naming

Create one branch for each change. The name is `<type>/<name>`:

- `<type>` is one of the [allowed commit types](#allowed-types-and-scopes): `feat`, `fix`, `docs`, `ci`, `test`, `refactor`, `chore`, `build`, or `perf`.
- `<name>` has lowercase words with hyphens between them. Do not use dots or underscores.

```bash
git switch develop
git switch -c feat/spaside-led-map        # a new feature
git switch -c fix/heater-setpoint-decode  # a bug fix
```

The **Branch Name** check examines each pull request. It is a [required status check](https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-protected-branches/about-protected-branches#require-status-checks-before-merging) on `develop` and `main`, so a branch with an incorrect name cannot merge. The check also accepts `develop`, `main`, and `dependabot/**`. The **Policy** check rejects names with dots or underscores.

CI builds a `push` only on `main` and `develop`. It builds other branches only when they have a **pull request** into `develop` or `main` (see `.github/workflows/ci.yml`).

### Hotfix branches

A hotfix is an urgent correction that cannot wait for the next release from `develop`. Create the branch from `main`:

```bash
git switch main
git switch -c fix/crash-on-empty-config
```

Merge a hotfix into `main`, which then gets a tag. Also merge it into `develop`, so that the next release includes it.

### Worktrees for parallel work

To work on more than one branch at the same time on one machine, use git worktrees. [docs/worktrees.md](worktrees.md) gives the layout, the names, and a procedure to build a worktree quickly with the vcpkg of the main checkout.

## Submitting a pull request

For a change that is **not a hotfix**:

1. Create a branch from `develop` (for example `feat/my-new-feature`).
2. Make your change. **Include tests**, and **update the documentation that describes the behaviour** (see [Keeping documentation in sync](#keeping-documentation-in-sync)).
3. Run the full test suite. Make sure that all tests pass (see [Building and testing before you push](#building-and-testing-before-you-push)).
4. If a user can see the change, add a [changelog fragment](#changelog-fragments).
5. Commit in the [Conventional Commits format](#commit-message-format).
6. Run the static checks: `python3 tools/ci/precheck.py`. This requires a checkout of `icl-common-infra` in the same parent directory. As an alternative, set `ICL_COMMON_INFRA` to its path. If you change C++ files, ignore the `clang-format` failures. This repository has no `.clang-format` file, and CI does not examine the format.
7. Open a pull request into `develop`, and answer the review comments.

For a **hotfix**:

1. Create a branch from `main`.
2. Open a pull request into `main`.
3. After it merges into `main`, also merge the correction into `develop`.

Each pull request must include tests for the change, and all tests must pass. CI runs the C++ build and tests, the Playwright tests of the web UI, the Matter bridge checks, and a check of the Docker image. For a description of each job, see [docs/ci-cd.md](ci-cd.md). For the current list of checks, see [`.github/workflows/ci.yml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/.github/workflows/ci.yml).

## Changelog fragments

If a user can see the change, add one file to `changelog.d/` with the name `<slug>.<type>.md`. For the rules, see [`changelog.d/README.md`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/changelog.d/README.md). Do not edit `CHANGELOG.md`, because the release procedure makes it from the fragments.

If a pull request changes code and has no fragment, the **Policy** check fails. If a user cannot see the change, add the `no-changelog` label to the pull request and run the check again.

## Merging

The default is **Squash and Merge** into `develop`. Each feature or bug fix is then one commit, which is easy to read and easy to revert.

Before you merge, make sure that the title of the pull request is a valid [Conventional Commit](#commit-message-format). The title becomes the subject of the commit.

If a pull request contains more than one feature or fix, select one of these:

- **Squash and Merge** makes one commit on `develop`.
- **Create a merge commit** keeps the commits of your branch. Use it only if the separate commits are important.

## Commit message format

This project uses [Conventional Commits](https://www.conventionalcommits.org/). Each commit message has this format:

```
<type>(<scope>): <subject>

<body>

<footer>
```

- **type** — required. One of the [allowed types](#allowed-types-and-scopes).
- **scope** — optional. The area of the code, in parentheses. If there is more than one scope, put commas between them.
- **subject** — required. A short summary on the first line, in the imperative ("add", and not "added" or "adds"). Do not put a period at the end. Use a maximum of approximately 72 characters.
- **body** — optional. The reason for the change and what changed, in the present tense. Put an empty line before it.
- **footer** — optional. The related issues (for example `Closes #42`) and breaking changes.

Examples from this repository:

```text
fix(cicd): keep runner thin disks lean with discard + hourly fstrim
ci(codescanning): scan only new code; skip the develop->main duplicate
test(integration): expect median-smoothed hub salt in transitions replay
refactor(webui): give Schedules form inputs their own .sched-input class
feat(webui,jandy): tailored device cards, robust command dispatch, RSSA presence-gating fix
docs(spaside): mark the iAQ spa-switch writer IMPLEMENTED
```

A full message with a body and a footer:

```text
fix(chlorinator): smooth AquaRite salt/health flapping

The reported salt concentration flapped between adjacent samples because
each raw reading was published unfiltered. Apply median smoothing before
writing to the DataHub and surface cell warnings.

Closes #57
```

### Breaking changes

If a change is not compatible with earlier versions, put a `!` before the colon. Describe the change in a `BREAKING CHANGE:` footer:

```text
feat(api)!: rename expected_auxillary_count to expected_aux_count

BREAKING CHANGE: the /api/equipment response field expected_auxillary_count
is renamed to expected_aux_count. Update any client that reads it.
```

### Reverts

To revert a commit, use the `revert` type. Put the subject and the hash of that commit in the message:

```text
revert: feat(webui,jandy): tailored device cards and robust command dispatch

This reverts commit a1b2c3d. The command-dispatch change regressed the
OneTouch home page; reverting until the RSSA gating is fixed.
```

## Allowed types and scopes

Use one of these types. Put the area of the code in the **scope**, and not in the type.

| Type       | Use for                                                        |
|------------|----------------------------------------------------------------|
| `feat`     | A new feature.                                                 |
| `fix`      | A bug fix.                                                     |
| `docs`     | Documentation only.                                            |
| `ci`       | CI/CD workflows, GitHub Actions, runner configuration.         |
| `test`     | New or corrected tests.                                        |
| `refactor` | A code change that is not a bug fix or a feature.              |
| `chore`    | Maintenance, tools, dependencies.                              |
| `build`    | Build system, CMake, vcpkg, packages.                          |
| `perf`     | A change that improves performance.                            |

There is no fixed list of **scopes**, but use the names that are already in the history. Common scopes are `jandy`, `pentair`, `webui`, `chlorinator`, `cicd`, `matter`, `spaside`, `iaq`, `http`, and `integration`. If a change has more than one area, use commas, for example `feat(webui,jandy): ...`.

**Important:** some old commits use a scope as the type, for example `jandy:`, `release:`, `spaside:`, `epump:`, `core:`, and `docker:`. These are **not** valid types. Write `fix(jandy): ...`, and not `jandy: ...`.

## No attribution trailers

Do not add attribution or co-author trailers to commit messages, pull request descriptions, or generated text. The **Policy** check examines each commit and the body of the pull request. It permits only the trailers `Signed-off-by`, `Changelog`, and `Checks`. `.claude/settings.json` disables the trailers of Claude Code. The [`strip-footers.yml`](ci-cd.md#attribution-footers-strip-footersyml) workflow removes footers from pull requests, issues, comments, and reviews.

## Commit identity

The owner is the author and the committer of each commit in this repository. A tool must not be one of these. Cloud development containers can have the name of a tool in their global git configuration. Before the first commit, set the identity in the clone:

```bash
git config user.name iainchesworth
git config user.email iainchesworth@users.noreply.github.com
git config commit.gpgsign false   # only in a cloud container: its key is not the key of the owner
```

The **Commit Identity** check examines each commit of a pull request into `develop`. To run it locally, use `python3 tools/ci/check_commit_identity.py --range origin/develop..HEAD`. If you contribute from a fork, commit with your own name. The check does not run for forks.

## Release tagging

A release has a semantic version tag on `main` with the prefix `v`, for example `v1.0.0`, or `v1.0.0-beta.1` for a prerelease. When you push a `v*` tag, the release pipeline (`.github/workflows/release.yml`) starts. It builds the packages, publishes the Docker image, and creates the GitHub release.

The pipeline rejects a tag that is not `v<MAJOR>.<MINOR>.<PATCH>[-(alpha|beta|rc).<N>]`. It also rejects a tag if its commit is not in `main`. Do not use the old names `release-YYYYMMDD-vX.Y.Z`.

For the version rules and the release procedure, see [docs/releasing.md](releasing.md). Most contributors do not create releases.

## Building and testing before you push

Before you open a pull request, build the project and run the full test suite. For the requirements, the scripts, and the presets of each platform, see [INSTALL.md](INSTALL.md).

Use the configure, build, and test presets with the same platform name:

```bash
cmake --preset config-linux-gcc
cmake --build --preset build-linux-gcc
ctest --preset test-linux-gcc
```

On Windows, the presets are `config-windows-msvc-debug`, `build-windows-msvc-debug`, and `test-windows-msvc-debug`.

All tests must pass. If you correct a bug, add a regression test that fails before the correction and passes after it.

The RS-485 message decoders read data that is not trusted. They are in `src/jandy/messages/**`, `src/pentair/messages/**`, the generators and factories, and the framing and checksum code. If you change them, also do the fuzz tests in [docs/fuzzing.md](fuzzing.md). If a fuzz test finds a crash, correct the cause, and do not make the parser less strict. The unit test `test_protocol_fuzz_smoke.cpp` examines this code in the usual test suite, also without a Clang build.

### Platform-specific code

CMake selects the code for each operating system, and not the preprocessor. Put code that is different for each OS in `src/core/platform/<os>/`, with a shared header. The `if(WIN32)/if(LINUX)/if(APPLE)` blocks in `src/core/CMakeLists.txt` select the files. Do not use `#ifdef _WIN32` or `#elif !defined(__APPLE__)` in shared code.

For the full rules, the procedure, and the exceptions, see [docs/platform-isolation.md](platform-isolation.md). The **Platform Macros** check (`scripts/check-os-macros.ps1`) fails if a pull request adds an OS macro to shared code. The **Policy** check also fails for a condition on the compiler or the architecture, and for more directives in a file than `tools/preprocessor-baseline.json` permits.

## Keeping documentation in sync

If a pull request changes the behaviour, update the documentation **in the same pull request**. A document that does not agree with the code is a defect.

| If you change this | Update this |
|---|---|
| HTTP routes, WebSocket events, or JSON schemas | `assets/web/api/swagger.yaml` *and* [docs/usage-and-api.md](usage-and-api.md) |
| Command-line options, configuration keys, or defaults | [docs/configuration.md](configuration.md), and the guide for the area (MQTT and Home Assistant, hardware, Raspberry Pi) |
| Authentication, TLS, or network defaults | [docs/SECURITY.md](SECURITY.md) |
| CI workflows, Packer or runner images, or the release procedure | [docs/ci-cd.md](ci-cd.md) or [docs/releasing.md](releasing.md) |
| Build presets or installation steps | [docs/INSTALL.md](INSTALL.md) |
| Opcodes or message types of a protocol | the related protocol document in `docs/` |
| The appearance of the web UI (layout, theme, navigation, views, controls, login screens, list of languages) | the related screenshots (see below) |

Write the text to agree with [docs/writing-style.md](writing-style.md). Refer to symbols, routes, option names, and section headings. Do not refer to line numbers (`file.cpp:NNN`), because they change frequently. The design records (`docs/design/async_migration_*.md`, `docs/design/cicd-redesign.md`) are correct only for their date, so do not use their line numbers.

### Documentation screenshots

The README and the documentation (`index.md`, `usage-and-api.md`, `SECURITY.md`, and this file) use the PNG files in `docs/assets/`. **A screenshot that does not agree with the web UI is a defect.** Do not make screenshots manually. [`scripts/capture-doc-screenshots.js`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/scripts/capture-doc-screenshots.js) makes all of them. It starts the real binary and replays the recorded RS-485 fixtures, the same as the Playwright tests.

If your change makes a screenshot incorrect, make it again in the same pull request:

```bash
npx playwright install chromium                      # one time
AQUALINK_EXE=<path-to-built-binary> node scripts/capture-doc-screenshots.js
# or a subset:  ... capture-doc-screenshots.js --only hero,trends
```

If you add a new part of the UI to the documentation, add its screenshot to the script. The next person can then make it again.

## Contributing translations

The web UI gets all its text from one catalog for each language. To add or improve a language, you do not change C++ code or the build system. For the details, see [docs/i18n.md](i18n.md). We made the first translations with a machine and examined only their structure. Corrections from native speakers are thus very useful.

![The About page lists every shipped language; new locales appear here automatically once registered](assets/webui-about-languages.png)

### Improving an existing translation

The catalogs are JavaScript files, `assets/web/i18n/<code>.js`. Each file is one list of `'namespace.key': 'string'` entries. Change the **value**, and never the key. Then open a pull request with the type `fix(webui)`.

Obey these rules. CI examines the ones about structure:

- Keep the name of each `{placeholder}` the same as in the English value. You can change its position in the sentence.
- Keys that end with `_html` contain markup. Translate the text, but do not change the tags and attributes.
- Plural keys end with a CLDR category (`.one`, `.other`). Translate each form with the plural rules of your language. Do not add or remove these keys.
- Do not translate technical terms: product names (AquaLink, Home Assistant, MQTT, Matter), protocol terms (RS-485, WebSocket), and enum values in error text. Also do not translate `Guest` when it is the name of the built-in group.
- Use the same tone and the same terms as the file. For example, German uses the Sie-form, and French uses the typographic apostrophe.
- The English file (`en.js`) is the source, in British English ("colour", "centre", "licence", "organise"). See [docs/i18n.md](i18n.md#key-conventions).

Before you push, run this check:

```bash
pwsh scripts/check-i18n-keys.ps1
```

The script makes sure that each language has the same keys and placeholders as English. The `i18n-catalogs` job in CI runs the same script on each pull request. The Playwright tests also fail if the UI shows text that is not in the catalog.

### Adding a language

1. Copy `assets/web/i18n/en.js` to `assets/web/i18n/<code>.js`. Use the BCP-47 language code in lowercase. Change the code in the registration line, and translate the values with the rules above.
2. Add the language to `SUPPORTED_LOCALES` in `assets/web/scripts/i18n.js`. Give its name in its own language, so that all users can find their language. Also give the text direction (`ltr` or `rtl`). If the default numbering system is incorrect or different between browsers, set `numberLocale` (see the `ar` entry).
3. If the fonts do not include the script of the language, add a font. See "Fonts and scripts" in [docs/i18n.md](i18n.md). There are two methods: a Noto subset with `unicode-range`, as for Arabic and Hebrew, or a system font list for `html[lang='xx']`, as for Japanese and Chinese. If you include a font, also add an end-to-end test that it loads. Then add its notice to `assets/web/scripts/config/third-party-notices.js` (About → Licences), or the tests fail.
4. Run the check above and the Playwright test (`npx playwright test e2e/i18n.spec.ts`). For its requirements, see [docs/i18n.md](i18n.md). The tests find the new language automatically.
5. Open a pull request with the type `feat(webui)`. No other changes are necessary. The build includes all of `assets/web`, and the UI gets the list of languages from `SUPPORTED_LOCALES`.

A right-to-left language requires no layout changes. The stylesheets use logical properties, and the `dir` field sets the direction. If a part of the UI does not change its direction, report it as a bug.
