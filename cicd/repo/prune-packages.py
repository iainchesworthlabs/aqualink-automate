#!/usr/bin/env python3
"""Remove old versions from the APT and DNF package repositories (publish-repos.yml).

The repositories are on GitHub Pages, which has a limit of 1 GB, and each version adds about 54 MB. This script keeps the
newest versions. It removes an older package file only when the GitHub release of that version has the same package, so that
each version stays available for download.

    gh api --paginate --slurp "repos/<owner>/<repo>/releases?per_page=100" > releases.json
    python3 cicd/repo/prune-packages.py --pages pages --releases releases.json --keep 5

Run it before `createrepo_c`. The names of the removed files go to stdout, relative to --pages, one on each line. It keeps,
with a warning, a file whose name it cannot read. It also keeps the packages that the APT index lists.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

DEB = re.compile(r"^aqualink-automate_(?P<core>\d+\.\d+\.\d+)(?:~(?P<pre>[a-z]+\.\d+))?_[a-z0-9]+\.deb$")
# CPack gives a prerelease the RPM release 0.<prerelease>, and a final version the release 1.
RPM = re.compile(r"^aqualink-automate-(?P<core>\d+\.\d+\.\d+)-(?:0\.(?P<pre>[a-z]+\.\d+)|\d+)\.[a-z0-9_]+\.rpm$")


def tag_of(name: str) -> str | None:
    """The release tag of a package file, or None if the name is not one that CPack makes."""
    match = DEB.match(name) or RPM.match(name)
    if not match:
        return None
    return f"v{match['core']}" + (f"-{match['pre']}" if match["pre"] else "")


def order(tag: str) -> tuple:
    """A sort key: 0.9.0 < 0.10.0, alpha < beta < rc, and a prerelease is older than its final version."""
    core, _, pre = tag[1:].partition("-")
    channel, _, number = pre.partition(".")
    return tuple(map(int, core.split("."))), not pre, channel, int(number or 0)


def released_files(releases: list) -> dict[str, set[str]]:
    """Tag to the names of its uploaded files. A draft is not public, so it does not count."""
    # `gh api --paginate --slurp` gives a list of pages.
    flat = [r for page in releases for r in (page if isinstance(page, list) else [page])]
    return {r["tag_name"]: {a["name"] for a in r["assets"] if a["state"] == "uploaded"} for r in flat if not r["draft"]}


def prune(pages: Path, releases: list, keep: int) -> tuple[list[Path], list[str]]:
    """Delete the old packages. Returns the removed files, relative to `pages`, and the warnings."""
    warnings, packages = [], {}
    for path in sorted([*pages.glob("apt/pool/**/*.deb"), *pages.glob("rpm/*.rpm")]):
        tag = tag_of(path.name)
        if tag:
            packages[path] = tag
        else:
            warnings.append(f"{path.name}: the name is not a known package name, so the file stays")

    newest = set(sorted(set(packages.values()), key=order)[-keep:])
    indexed = {
        pages / "apt" / line.split(":", 1)[1].strip()
        for index in pages.glob("apt/dists/*/*/binary-*/Packages")
        for line in index.read_text(encoding="utf-8").splitlines()
        if line.startswith("Filename:")
    }
    released = released_files(releases)

    removed = []
    for path, tag in packages.items():
        if tag in newest or path in indexed:
            continue
        # GitHub changes `~` in the name of an uploaded file to `.`.
        if path.name.replace("~", ".") not in released.get(tag, set()):
            warnings.append(f"{path.name}: the release {tag} does not have this package, so the file stays")
            continue
        path.unlink()
        removed.append(path.relative_to(pages))
    return removed, warnings


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pages", type=Path, required=True, help="a checkout of gh-pages, changed in place")
    parser.add_argument("--releases", type=Path, required=True, help="the releases of the repository, from the GitHub API")
    parser.add_argument("--keep", type=int, default=5, help="how many versions to keep (default: %(default)s)")
    args = parser.parse_args()
    if args.keep < 1:
        parser.error("--keep must be 1 or more")

    removed, warnings = prune(args.pages, json.loads(args.releases.read_text(encoding="utf-8")), args.keep)
    for warning in warnings:
        print(f"::warning::{warning}", file=sys.stderr)
    for path in removed:
        print(path.as_posix())


if __name__ == "__main__":
    main()
