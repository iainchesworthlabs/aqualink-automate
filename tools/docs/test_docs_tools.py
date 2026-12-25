"""Tests of the site tools: python3 -m unittest discover -s tools/docs -p 'test_*.py'"""

from __future__ import annotations

import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import build_redirects  # noqa: E402
import check_site  # noqa: E402

URL = "https://example.com/app/"
REPO_ROOT = build_redirects.REPO_ROOT


def write(path: Path, text: str = "") -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


class Temporary(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.site = Path(folder.name) / "site"
        self.pages = Path(folder.name) / "pages"


class Redirects(Temporary):
    def setUp(self) -> None:
        super().setUp()
        write(self.site / "index.html")
        write(self.site / "INSTALL/index.html")
        for name in ("apt/dists/stable/InRelease", "rpm/repodata/repomd.xml", "key.gpg", "install-apt.sh", "install-dnf.sh"):
            write(self.pages / name, name)
        write(self.pages / "index.html", "old")
        write(self.pages / "search/index.json", "old")

    def test_packages_stay_and_old_pages_go(self) -> None:
        self.assertEqual(build_redirects.build(self.site, self.pages, URL), 2)
        self.assertEqual((self.pages / "apt/dists/stable/InRelease").read_text(), "apt/dists/stable/InRelease")
        self.assertEqual((self.pages / "install-apt.sh").read_text(), "install-apt.sh")
        self.assertFalse((self.pages / "search").exists())
        self.assertIn('href="https://example.com/app/"', (self.pages / "index.html").read_text())
        self.assertIn('"https://example.com/app/INSTALL/"', (self.pages / "INSTALL/index.html").read_text())
        self.assertIn('base = "/app/"', (self.pages / "404.html").read_text())

    def test_second_run_changes_nothing(self) -> None:
        def contents() -> dict[str, str]:
            return {str(p): p.read_text() for p in self.pages.rglob("*") if p.is_file()}

        build_redirects.build(self.site, self.pages, URL)
        first = contents()
        build_redirects.build(self.site, self.pages, URL)
        self.assertEqual(contents(), first)

    def test_refuses_a_folder_without_the_packages(self) -> None:
        (self.pages / "key.gpg").unlink()
        with self.assertRaises(SystemExit):
            build_redirects.build(self.site, self.pages, URL)
        self.assertEqual((self.pages / "index.html").read_text(), "old")


class Check(Temporary):
    def page(self, name: str, body: str = "", head: str = "") -> None:
        address = URL + name.removesuffix("index.html")
        write(self.site / name, f'<head><link rel="canonical" href="{address}">{head}</head><body>{body}</body>')

    def setUp(self) -> None:
        super().setUp()
        for name in check_site.REQUIRED:
            self.page(name) if name.endswith(".html") else write(self.site / name)

    def test_a_good_site_passes(self) -> None:
        self.page("index.html", '<a href="INSTALL/#linux">x</a><a href="/other/">x</a><a href="https://github.com/">x</a>')
        self.page("INSTALL/index.html", '<h2 id="linux">x</h2>')
        self.assertEqual(check_site.check(self.site, URL), [])

    def test_a_link_into_the_demo_is_not_followed(self) -> None:
        self.page("index.html", f'<a href="demo/">x</a><a href="{URL}demo/">x</a>')
        self.assertEqual(check_site.check(self.site, URL), [])

    def test_problems_are_found(self) -> None:
        self.page("index.html", '<a href="gone/">x</a><a href="INSTALL/#gone">x</a><img src="https://cdn.example/x.png">')
        write(self.site / "support/index.html", '<link rel="canonical" href="https://example.com/">')
        write(self.site / "README.md")
        write(self.site / "a.css", '@import "https://fonts.example/x.css";')
        self.assertEqual(len(check_site.check(self.site, URL)), 6)


class SitePaths(unittest.TestCase):
    def test_the_workflow_has_the_same_paths(self) -> None:
        paths = json.loads((REPO_ROOT / "tools/docs/site_paths.json").read_text(encoding="utf-8"))["paths"]
        workflow = (REPO_ROOT / ".github/workflows/publish-site.yml").read_text(encoding="utf-8")
        block = re.search(r"^    paths:\n((?:      - .*\n)+)", workflow, re.MULTILINE)
        self.assertIsNotNone(block)
        self.assertEqual(re.findall(r'- "([^"]+)"', block.group(1)), paths)


if __name__ == "__main__":
    unittest.main()
