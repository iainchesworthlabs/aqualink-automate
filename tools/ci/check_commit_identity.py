#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that the owner, or an accepted bot, is the author and committer of each commit.

    python3 tools/ci/check_commit_identity.py --range origin/develop..HEAD

Cloud development containers set their own name and email address in the global git
configuration. Commits made there then show a tool as the committer, although nobody
chose it. The author alone is not enough: GitHub shows the committer too.

Merge commits are checked as well. Exits with 1 and one ::error:: line for each fault.
"""

from __future__ import annotations

import argparse
import subprocess
import sys

OWNER_EMAILS = {
    "iainchesworth@users.noreply.github.com",
    "7805095+iainchesworth@users.noreply.github.com",
    "iain.chesworth@gmail.com",
}
DEPENDABOT_EMAIL = "49699333+dependabot[bot]@users.noreply.github.com"
GITHUB_EMAIL = "noreply@github.com"  # the committer of a commit made on github.com

AUTHORS = OWNER_EMAILS | {DEPENDABOT_EMAIL}
COMMITTERS = OWNER_EMAILS | {GITHUB_EMAIL}

FIX = r"""
Set your identity in this clone, then correct the commits that are not merged yet:

    git config user.name iainchesworth
    git config user.email iainchesworth@users.noreply.github.com
    git rebase --rebase-merges --exec "git commit --amend --no-edit --author=\"iainchesworth <iainchesworth@users.noreply.github.com>\"" origin/develop
"""


def faults(log: str) -> list[str]:
    """The faults in the output of `git log --format=%h%x1f%an%x1f%ae%x1f%cn%x1f%ce%x1f%s`."""
    found = []
    for line in log.splitlines():
        commit, author, author_email, committer, committer_email, subject = line.split("\x1f", 5)
        for role, name, email, accepted in (
            ("author", author, author_email, AUTHORS),
            ("committer", committer, committer_email, COMMITTERS),
        ):
            if email.lower() not in accepted:
                found.append(f"{commit} {subject[:60]}: the {role} is {name} <{email}>")
    return found


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--range", required=True, help="commits to check, for example origin/develop..HEAD")
    args = parser.parse_args()

    log = subprocess.run(
        ["git", "log", "--format=%h%x1f%an%x1f%ae%x1f%cn%x1f%ce%x1f%s", "--end-of-options", args.range],
        stdout=subprocess.PIPE, encoding="utf-8", errors="replace", check=True,
    ).stdout
    found = faults(log)
    for fault in found:
        print(f"::error title=Commit identity::{fault}")
    print(f"{len(log.splitlines())} commits checked, {len(found)} faults")
    if found:
        print(FIX)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
