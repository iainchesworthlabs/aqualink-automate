#!/usr/bin/env python3
"""Decide whether a CI run must build and test, or whether an earlier run did it already.

The `changes` job of ci.yml runs this script. docs/ci-cd.md ("When CI builds") describes the rules.
It writes these outputs to GITHUB_OUTPUT:

    code        true if the change has files that can affect the build or the tests
    build       true if the build and test jobs must run
    tested_run  id of the earlier run that built and tested the same files, or empty

An earlier run is used only if it tested exactly the files of this commit. When a pull request is
merged with a merge commit M (parents: the target branch B, the pull request head H), and B is
already in the history of H, M has the same files as H. The pull request run tested H merged with an
older or equal B, so it tested the same files too. A problem of any kind (an API error, a missing
run) gives a full build.

Environment: GITHUB_REPOSITORY, GITHUB_EVENT_NAME, GITHUB_EVENT_PATH, GITHUB_SHA, GITHUB_OUTPUT and
GH_TOKEN (the `gh` CLI does the API calls).
"""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
from collections.abc import Callable
from datetime import datetime, timedelta, timezone

# Paths that never affect the build or the tests.
DOCS = re.compile(
    r"^(docs/|overrides/|tools/docs/|mkdocs\.yml$|\.github/workflows/(docs|publish-site)\.yml$|LICENSE|.*\.md$)"
)
# Paths that change the vcpkg packages. Caches that a pull request or the merge queue saves are not
# available to other branches, so a push to develop builds after such a change and saves them there.
DEPENDENCIES = re.compile(
    r"^(vcpkg\.json$|vcpkg-configuration\.json$|deps/vcpkg$|cmake/vcpkg/|cmake/toolchains/"
    r"|\.github/toolchain-versions\.json$|\.github/actions/setup-vcpkg-cache/)"
)
COMPARE_FILE_LIMIT = 300  # The compare API returns no more files than this.
NO_COMMIT = "0" * 40
TARGET_BRANCH = "develop"
WORKFLOW = "ci.yml"
STATUS_JOB = "CI Status"
BUILD_JOB = "Build & Test / Linux GCC"
# Runner images and tools change, so an old result is not used.
MAX_AGE = timedelta(hours=48)

Api = Callable[[str], object]


def gh_api(path: str) -> object:
    result = subprocess.run(["gh", "api", path], capture_output=True, text=True, check=False)
    if result.returncode:
        raise RuntimeError(f"gh api {path}: {result.stderr.strip()[:300]}")
    return json.loads(result.stdout)


def is_code(files: list[str]) -> bool:
    """An empty or truncated list counts as code."""
    return not files or len(files) >= COMPARE_FILE_LIMIT or any(not DOCS.match(name) for name in files)


def changes_dependencies(files: list[str]) -> bool:
    return not files or len(files) >= COMPARE_FILE_LIMIT or any(DEPENDENCIES.match(name) for name in files)


def pull_request_files(api: Api, repo: str, number: int) -> list[str]:
    names: list[str] = []
    page = 1
    while True:
        batch = api(f"repos/{repo}/pulls/{number}/files?per_page=100&page={page}")
        names += [entry["filename"] for entry in batch]
        if len(batch) < 100:
            return names
        page += 1


def compared_files(api: Api, repo: str, base: str, head: str) -> list[str]:
    return [entry["filename"] for entry in api(f"repos/{repo}/compare/{base}...{head}").get("files", [])]


def built_and_passed(api: Api, repo: str, sha: str, event: str, now: datetime) -> str:
    """The id of a CI run for `sha` that built the project and passed, or an empty string."""
    runs = api(f"repos/{repo}/actions/workflows/{WORKFLOW}/runs?head_sha={sha}&event={event}&per_page=20")
    for run in runs["workflow_runs"]:
        # A fork can change the workflow, so only a run from this repository counts.
        if (run.get("head_repository") or {}).get("full_name") != repo:
            continue
        if now - datetime.fromisoformat(run["created_at"].replace("Z", "+00:00")) > MAX_AGE:
            continue
        # The conclusion of the run comes some seconds after the required check, so read the jobs.
        jobs = api(f"repos/{repo}/actions/runs/{run['id']}/jobs?per_page=100")["jobs"]
        passed = {job["name"] for job in jobs if job["conclusion"] == "success"}
        if STATUS_JOB in passed and BUILD_JOB in passed:
            return str(run["id"])
    return ""


def find_pull_request_run(api: Api, repo: str, sha: str, now: datetime) -> str:
    """The pull request run that tested the same files as the merge commit `sha`."""
    commit = api(f"repos/{repo}/git/commits/{sha}")
    if len(commit["parents"]) != 2:
        return ""
    base, head = (parent["sha"] for parent in commit["parents"])
    if api(f"repos/{repo}/git/commits/{head}")["tree"]["sha"] != commit["tree"]["sha"]:
        return ""
    if api(f"repos/{repo}/compare/{base}...{head}")["status"] != "ahead":
        return ""
    # A pull request into another branch tests other files.
    pulls = [p for p in api(f"repos/{repo}/commits/{head}/pulls?per_page=100") if p["head"]["sha"] == head]
    if not pulls or any(p["base"]["ref"] != TARGET_BRANCH for p in pulls):
        return ""
    return built_and_passed(api, repo, head, "pull_request", now)


def plan(api: Api, repo: str, event: str, payload: dict, sha: str, now: datetime) -> dict[str, object]:
    if event == "pull_request":
        code = is_code(pull_request_files(api, repo, payload["pull_request"]["number"]))
        return {"code": code, "build": code, "tested_run": ""}

    if event == "merge_group":
        group = payload["merge_group"]
        files = compared_files(api, repo, group["base_sha"], group["head_sha"])
    elif event == "push" and payload.get("before") not in (None, "", NO_COMMIT):
        files = compared_files(api, repo, payload["before"], sha)
    else:  # A scheduled or manual run always builds.
        return {"code": True, "build": True, "tested_run": ""}

    if not is_code(files):
        return {"code": False, "build": False, "tested_run": ""}
    if event == "push" and changes_dependencies(files):
        return {"code": True, "build": True, "tested_run": ""}

    tested_run = find_pull_request_run(api, repo, sha, now)
    if not tested_run and event == "push":
        # The merge queue moves develop to the commit that it tested.
        tested_run = built_and_passed(api, repo, sha, "merge_group", now)
    return {"code": True, "build": not tested_run, "tested_run": tested_run}


def main() -> int:
    repo = os.environ["GITHUB_REPOSITORY"]
    event = os.environ["GITHUB_EVENT_NAME"]
    with open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8") as handle:
        payload = json.load(handle)
    try:
        result = plan(gh_api, repo, event, payload, os.environ["GITHUB_SHA"], datetime.now(timezone.utc))
    except Exception as error:  # noqa: BLE001 - a problem here must cause a build, not a failure
        print(f"::warning::CI could not decide what to skip, so it builds everything: {error}")
        result = {"code": True, "build": True, "tested_run": ""}

    lines = [f"{key}={str(value).lower()}" for key, value in result.items()]
    print("\n".join(lines))
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as handle:
        handle.write("\n".join(lines) + "\n")
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary and result["tested_run"]:
        url = f"https://github.com/{repo}/actions/runs/{result['tested_run']}"
        with open(summary, "a", encoding="utf-8") as handle:
            handle.write(f"[An earlier run]({url}) built and tested the same files, so this run does not repeat it.\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
