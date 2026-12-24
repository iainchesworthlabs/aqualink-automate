# Git worktrees and parallel development

*For contributors who work on more than one branch at the same time. This page tells you where to put worktrees, how to name them, and how to build them without a second copy of vcpkg (approximately 8 GB). For the branch and pull request rules, see [CONTRIBUTING.md](CONTRIBUTING.md). To build from source, see [INSTALL.md](INSTALL.md).*

Worktrees are optional. For one change at a time, one checkout and `git switch` are sufficient. Use a worktree if you want **more than one branch checked out at the same time**. For example, you can review one branch while a different branch builds.

## Contents

- [Why worktrees](#why-worktrees)
- [Naming and layout](#naming-and-layout)
- [Branch namespaces](#branch-namespaces)
- [Creating a worktree](#creating-a-worktree)
- [The reuse-vcpkg recipe](#the-reuse-vcpkg-recipe)
- [Building and testing in a worktree](#building-and-testing-in-a-worktree)
- [Cleaning up](#cleaning-up)
- [Parallel and multi-agent orchestration](#parallel-and-multi-agent-orchestration)
- [Quick reference](#quick-reference)

## Why worktrees

A worktree is a second working directory for the same `.git`. Each worktree has its **own** branch, build directory, and uncommitted changes. The history, the remotes, and the objects are shared. This has these advantages:

- A build in one worktree does not change a build in a different worktree.
- Changes stay on separate branches. If they are in different parts of the source, they merge with few conflicts (see [Parallel and multi-agent orchestration](#parallel-and-multi-agent-orchestration)).
- All worktrees can **share** the vcpkg dependencies of the main checkout (see [The reuse-vcpkg recipe](#the-reuse-vcpkg-recipe)).

## Naming and layout

Obey these two rules:

1. **Put all worktrees in one directory *outside* the repository, on a disk with sufficient space.** Do not put a worktree inside the main checkout. A second full debug build uses many gigabytes. If the disk is full, the linker fails, and the error message frequently does not tell you the cause.

2. **Give the directory the same name as the last part of the branch name.** You can then see which directory has which branch.

| Placeholder | Meaning | Example (Windows) |
|-------------|---------|--------------------------|
| `<worktrees-root>` | The directory for all worktrees, outside the repository | `C:\aa-wt` |
| `<name>` | A short name for the task. Use it for the directory and the branch | `labels-cache` |
| `<main-tree>` | The path of your main checkout | `R:\aqualink-automate` |

Example: the directory `C:\aa-wt\labels-cache` has the branch `feat/labels-cache`.

> The paths are examples. On Linux or macOS, you can use `~/aa-wt`.

## Branch namespaces

Worktree branches have the same names as all other branches: `<type>/<name>`. The permitted types are `feat/`, `fix/`, `docs/`, `ci/`, `test/`, `refactor/`, `chore/`, `build/`, and `perf/`. The **Branch Name** job in CI examines each pull request, and fails if the name is incorrect. For the full rules, see [CONTRIBUTING.md](CONTRIBUTING.md#branch-naming).

There is one special namespace for worktrees:

- **`claude/<name>`** is for branches that Claude Code makes for its own worktrees, in `.claude/worktrees/<name>` (git ignores this directory). These branches are **local only**. Merge the change into `develop` **locally**, and then push `develop`. Do not push the `claude/*` branch.

  A `claude/*` branch **cannot merge through a pull request**, because the Branch Name check fails. If you want a pull request, first put the work on a `<type>/<name>` branch.

## Creating a worktree

This command operates on all platforms:

```bash
git worktree add <worktrees-root>/<name> -b <type>/<name> develop
```

It makes the directory and a new branch from `develop`, and checks out the branch there. `develop` can stay checked out in the main checkout. Two worktrees cannot check out the *same* branch.

At the first configure, the worktree usually downloads its **own** `deps/vcpkg` submodule (approximately 8 GB). To prevent this, use the procedure in the next section.

## The reuse-vcpkg recipe

With this procedure, the worktree uses the vcpkg and the binary cache of the main checkout.

1. **Prevent the download of the submodule.** The root `CMakeLists.txt` downloads `deps/vcpkg` if `deps/vcpkg/.vcpkg-root` is missing. Make an **empty** file with this name:

   ```bash
   # from inside <worktrees-root>/<name>
   :> deps/vcpkg/.vcpkg-root          # makes an empty file
   ```

2. **Use the toolchain of the main checkout.** Put a `CMakeUserPresets.json` file *in the worktree*. Git ignores this file. The preset changes the toolchain file, the build directory, and clang-tidy:

   ```jsonc
   {
     "version": 9,
     "configurePresets": [
       {
         "name": "wt",
         "inherits": "config-windows-msvc-debug",
         "toolchainFile": "<main-tree>/deps/vcpkg/scripts/buildsystems/vcpkg.cmake",
         "binaryDir": "${sourceDir}/build/wt",
         "cacheVariables": { "ENABLE_CLANG_TIDY": "OFF" }
       }
     ],
     "buildPresets":   [ { "name": "wt", "configurePreset": "wt" } ],
     "testPresets":    [ { "name": "wt", "configurePreset": "wt", "output": { "outputOnFailure": true } } ]
   }
   ```

   On Linux or macOS, use `config-linux-gcc-debug` or `config-macos-llvm-debug` for `inherits`, and forward slashes in `<main-tree>`. The debug presets set `ENABLE_CLANG_TIDY` to `ON`, which makes the build much slower.

3. **Build with this preset.** The packages go into `binaryDir/vcpkg_installed` of the worktree. The main checkout does not change.

```bash
cmake --preset wt
cmake --build --preset wt
ctest --preset wt
```

**All these worktrees share the `.vcpkg-root` lock.** A configure can thus wait for a different build that uses vcpkg. If you frequently do many builds at the same time, give the worktree its **own** vcpkg:

1. Run `git -C <worktrees-root>/<name> submodule update --init deps/vcpkg`.
2. Remove `toolchainFile` from the preset.

This uses approximately 8 GB more disk space, but the builds do not wait.

> **Do not** let vcpkg *install* packages into a shared directory (for example, through a junction from `deps/vcpkg` to the main checkout). All the builds then wait for the lock, and one worktree changes the files of another. Use the toolchain method above, or give the worktree its own submodule.

## Building and testing in a worktree

The instructions in [INSTALL.md](INSTALL.md) also apply in a worktree. Only the preset name (`wt`) and the build directory are different. With the binary cache, the first configure takes seconds, and not minutes.

If the disk has little space, decrease the number of parallel jobs: `cmake --build --preset wt --parallel 2`.

## Cleaning up

Remove a worktree with git. Do not only delete the directory, because git also keeps data about the worktree.

```bash
git worktree remove --force <worktrees-root>/<name>
```

`--force` is necessary because the worktree contains a build directory. If the worktree has its **own** vcpkg submodule, use `--force` **two times** (`git worktree remove --force --force …`). With only one, git does not remove the worktree.

To get more disk space, delete `deps/vcpkg/{buildtrees,packages,downloads}` in the main checkout. This is safe, because vcpkg makes these directories again when they are necessary.

## Parallel and multi-agent orchestration

You can use this method for many branches, or for many automated agents. Give each one its own worktree and a **different part of the source**.

- **Use one worktree and one branch for each task.** Start all the branches from `develop`. If the parts of the source are different, there are usually no conflicts. Git merges added lines in `CMakeLists.txt` automatically.
- **Select the order of the merges.** Merge small, local features first. Merge a large refactor **last**, so that the other branches do not have to adapt to it.
- **Remember the shared resources.** All the worktrees share the disk, the CPU, and possibly the vcpkg lock. If many builds operate at the same time, give the worktrees their own vcpkg. If the disk has little space, decrease `--parallel`.
- **Give the paths when you commit.** If more than one agent uses the same tree, `git commit` can include the staged changes of a different agent. Use `git commit -- <paths>`. First use `git add` for new files, because a commit with paths does not include untracked files.

## Quick reference

| Task | Command |
|------|---------|
| Make a worktree from `develop` | `git worktree add <worktrees-root>/<name> -b <type>/<name> develop` |
| Prevent the vcpkg download | `:> <worktrees-root>/<name>/deps/vcpkg/.vcpkg-root` |
| Configure, build, and test (local preset) | `cmake --preset wt && cmake --build --preset wt && ctest --preset wt` |
| Give the worktree its own vcpkg | `git -C <worktrees-root>/<name> submodule update --init deps/vcpkg` |
| List the worktrees | `git worktree list` |
| Remove a worktree | `git worktree remove --force <worktrees-root>/<name>` (two times `--force` if it has its own vcpkg) |
