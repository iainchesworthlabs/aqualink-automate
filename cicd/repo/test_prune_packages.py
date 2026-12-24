"""Tests of prune-packages.py: python3 -m unittest discover -s cicd/repo -p 'test_*.py'"""

from __future__ import annotations

import importlib.util
import tempfile
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location("prune_packages", Path(__file__).with_name("prune-packages.py"))
prune_packages = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prune_packages)

VERSIONS = [("0.9.0", "beta.5"), ("0.10.0", "beta.2"), ("0.10.0", "beta.10"), ("0.10.0", ""), ("0.11.0", "beta.1")]


def names(core: str, pre: str) -> tuple[str, str]:
    return (
        f"aqualink-automate_{core}{'~' + pre if pre else ''}_amd64.deb",
        f"aqualink-automate-{core}-{'0.' + pre if pre else '1'}.x86_64.rpm",
    )


def release(core: str, pre: str, **changes: object) -> dict:
    assets = [{"name": name.replace("~", "."), "state": "uploaded"} for name in names(core, pre)]
    return {"tag_name": f"v{core}{'-' + pre if pre else ''}", "draft": False, "assets": assets, **changes}


class Prune(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.pages = Path(folder.name)
        self.pool = self.pages / "apt/pool/main/a/aqualink-automate"
        self.pool.mkdir(parents=True)
        (self.pages / "rpm").mkdir()
        for version in VERSIONS:
            deb, rpm = names(*version)
            (self.pool / deb).touch()
            (self.pages / "rpm" / rpm).touch()
        self.releases = [release(*version) for version in VERSIONS]

    def left(self) -> set[str]:
        return {p.name for p in self.pages.rglob("*") if p.is_file()}

    def test_the_newest_versions_stay(self) -> None:
        removed, warnings = prune_packages.prune(self.pages, [self.releases[:2], self.releases[2:]], 3)
        self.assertEqual({p.name for p in removed}, {*names("0.9.0", "beta.5"), *names("0.10.0", "beta.2")})
        self.assertEqual(self.left(), {n for v in VERSIONS[2:] for n in names(*v)})
        self.assertEqual(warnings, [])

    def test_a_package_that_the_release_does_not_have_stays(self) -> None:
        self.releases[0]["assets"].pop()  # no RPM
        self.releases[1]["draft"] = True
        removed, warnings = prune_packages.prune(self.pages, self.releases, 3)
        self.assertEqual([p.name for p in removed], [names("0.9.0", "beta.5")[0]])
        self.assertEqual(len(warnings), 3)

    def test_an_indexed_package_and_an_unknown_file_stay(self) -> None:
        deb = names("0.9.0", "beta.5")[0]
        index = self.pages / "apt/dists/stable/main/binary-amd64/Packages"
        index.parent.mkdir(parents=True)
        index.write_text(f"Package: aqualink-automate\nFilename: pool/main/a/aqualink-automate/{deb}\n", encoding="utf-8")
        (self.pages / "rpm/other-1.0.rpm").touch()
        _, warnings = prune_packages.prune(self.pages, self.releases, 1)
        self.assertIn(deb, self.left())
        self.assertIn("other-1.0.rpm", self.left())
        self.assertEqual(len(warnings), 1)

    def test_nothing_goes_when_there_are_few_versions(self) -> None:
        self.assertEqual(prune_packages.prune(self.pages, self.releases, 5), ([], []))


if __name__ == "__main__":
    unittest.main()
