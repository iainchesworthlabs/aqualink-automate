"""Tests of plan_ci.py: python3 -m unittest discover -s tools/ci -p 'test_*.py'"""

from __future__ import annotations

import unittest
from datetime import datetime, timezone

import plan_ci

REPO = "owner/app"
NOW = datetime(2026, 1, 10, 12, 0, tzinfo=timezone.utc)
BASE, HEAD, MERGE = "b" * 40, "a" * 40, "c" * 40


class FakeGitHub:
    """A pull request with the head HEAD that was merged into develop (at BASE) as MERGE."""

    def __init__(self) -> None:
        self.files = ["src/core/app.cpp"]
        self.trees = {HEAD: "tree", MERGE: "tree"}
        self.parents = [BASE, HEAD]
        self.compare_status = "ahead"
        self.pull_bases = ["develop"]
        self.runs = {("pull_request", HEAD): self.run(1)}
        self.jobs = {1: self.passed()}

    @staticmethod
    def run(run_id: int, repo: str = REPO, created: str = "2026-01-10T09:00:00Z") -> dict:
        return {"id": run_id, "created_at": created, "head_repository": {"full_name": repo}}

    @staticmethod
    def passed(status: str = "success", build: str = "success") -> list[dict]:
        return [
            {"name": plan_ci.STATUS_JOB, "conclusion": status},
            {"name": plan_ci.BUILD_JOB, "conclusion": build},
        ]

    def __call__(self, path: str) -> object:
        path = path.removeprefix(f"repos/{REPO}/")
        if path.startswith("pulls/"):
            page = int(path.rsplit("=", 1)[1])
            return [{"filename": name} for name in self.files[(page - 1) * 100 : page * 100]]
        if path.startswith("compare/"):
            return {"status": self.compare_status, "files": [{"filename": name} for name in self.files]}
        if path.startswith("git/commits/"):
            sha = path.rsplit("/", 1)[1]
            return {"tree": {"sha": self.trees[sha]}, "parents": [{"sha": parent} for parent in self.parents]}
        if path.startswith("commits/"):
            return [{"head": {"sha": HEAD}, "base": {"ref": ref}} for ref in self.pull_bases]
        if path.startswith("actions/workflows/"):
            query = dict(part.split("=") for part in path.split("?")[1].split("&"))
            run = self.runs.get((query["event"], query["head_sha"]))
            return {"workflow_runs": [run] if run else []}
        if path.startswith("actions/runs/"):
            return {"jobs": self.jobs[int(path.split("/")[2])]}
        raise AssertionError(path)


class Plan(unittest.TestCase):
    def setUp(self) -> None:
        self.github = FakeGitHub()

    def plan(self, event: str) -> dict:
        payload = {
            "pull_request": {"pull_request": {"number": 7}},
            "merge_group": {"merge_group": {"base_sha": BASE, "head_sha": MERGE}},
            "push": {"before": BASE},
        }.get(event, {})
        return plan_ci.plan(self.github, REPO, event, payload, MERGE, NOW)

    def assert_builds(self, event: str = "merge_group") -> None:
        self.assertEqual(self.plan(event), {"code": True, "build": True, "tested_run": ""})

    def test_pull_request_with_code_builds(self) -> None:
        self.assert_builds("pull_request")

    def test_documentation_only_never_builds(self) -> None:
        self.github.files = ["docs/index.md", "README.md", "mkdocs.yml"]
        for event in ("pull_request", "merge_group", "push"):
            self.assertEqual(self.plan(event), {"code": False, "build": False, "tested_run": ""})

    def test_pull_request_files_come_from_all_pages(self) -> None:
        self.github.files = [f"docs/{number}.md" for number in range(100)] + ["src/a.cpp"]
        self.assert_builds("pull_request")

    def test_no_files_or_a_truncated_list_builds(self) -> None:
        for files in ([], ["docs/a.md"] * plan_ci.COMPARE_FILE_LIMIT):
            self.github.files = files
            self.assert_builds("pull_request")
            self.assert_builds("push")

    def test_scheduled_and_manual_runs_build(self) -> None:
        self.assert_builds("schedule")
        self.assert_builds("workflow_dispatch")

    def test_queue_and_push_use_the_pull_request_run(self) -> None:
        for event in ("merge_group", "push"):
            self.assertEqual(self.plan(event), {"code": True, "build": False, "tested_run": "1"})

    def test_push_uses_the_queue_run(self) -> None:
        self.github.compare_status = "diverged"  # The pull request was behind, so the queue built it.
        self.assert_builds("merge_group")
        self.github.runs[("merge_group", MERGE)] = self.github.run(2)
        self.github.jobs[2] = self.github.passed()
        self.assertEqual(self.plan("push"), {"code": True, "build": False, "tested_run": "2"})

    def test_push_with_new_dependencies_builds(self) -> None:
        for name in ("vcpkg.json", "deps/vcpkg", "cmake/vcpkg/triplets/x64-linux-gcc.cmake"):
            self.github.files = [name]
            self.assert_builds("push")
            self.assertFalse(self.plan("merge_group")["build"])

    def test_branch_behind_develop_builds(self) -> None:
        self.github.compare_status = "diverged"
        self.assert_builds()

    def test_different_files_build(self) -> None:
        self.github.trees[MERGE] = "other"
        self.assert_builds()

    def test_squash_commit_builds(self) -> None:
        self.github.parents = [BASE]
        self.assert_builds()

    def test_pull_request_into_another_branch_builds(self) -> None:
        for bases in ([], ["main"], ["develop", "main"]):
            self.github.pull_bases = bases
            self.assert_builds()

    def test_unusable_runs_build(self) -> None:
        self.github.jobs[1] = self.github.passed(status="failure")
        self.assert_builds()
        self.github.jobs[1] = self.github.passed(build="skipped")
        self.assert_builds()
        self.github.jobs[1] = self.github.passed()
        self.github.runs[("pull_request", HEAD)] = self.github.run(1, repo="fork/app")
        self.assert_builds()
        self.github.runs[("pull_request", HEAD)] = self.github.run(1, created="2026-01-08T11:59:00Z")
        self.assert_builds()
        self.github.runs = {}
        self.assert_builds()


if __name__ == "__main__":
    unittest.main()
