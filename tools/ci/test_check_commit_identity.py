#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for check_commit_identity.py: python3 tools/ci/test_check_commit_identity.py"""

import unittest

from check_commit_identity import DEPENDABOT_EMAIL, GITHUB_EMAIL, faults

OWNER = ("iainchesworth", "iainchesworth@users.noreply.github.com")
TOOL = ("Tool", "noreply@example.com")
GITHUB = ("GitHub", GITHUB_EMAIL)
DEPENDABOT = ("dependabot[bot]", DEPENDABOT_EMAIL)


def commit(author, committer):
    return "\x1f".join(("abc1234", *author, *committer, "fix: a change"))


class FaultsTests(unittest.TestCase):
    def test_accepted_identities(self):
        log = "\n".join((commit(OWNER, OWNER), commit(OWNER, GITHUB), commit(DEPENDABOT, GITHUB)))
        self.assertEqual(faults(log), [])

    def test_a_tool_as_committer_only(self):
        self.assertEqual(faults(commit(OWNER, TOOL)),
                         ["abc1234 fix: a change: the committer is Tool <noreply@example.com>"])

    def test_a_tool_as_author_and_committer(self):
        self.assertEqual(len(faults(commit(TOOL, TOOL))), 2)

    def test_a_tool_as_author_of_a_commit_made_on_github(self):
        self.assertEqual(len(faults(commit(TOOL, GITHUB))), 1)

    def test_no_commits(self):
        self.assertEqual(faults(""), [])


if __name__ == "__main__":
    unittest.main()
