#!/usr/bin/env python3
"""Replace the old documentation site on GitHub Pages with redirects to the new one.

The documentation was at https://iainchesworthlabs.github.io/aqualink-automate/, on the branch `gh-pages`. The signed APT
and DNF repositories are on the same branch and stay there, because each installed system has that address in its package
manager. This script takes the built site and a checkout of `gh-pages`, and:

  - keeps the files of the package repositories (KEEP),
  - removes everything else, and
  - writes one redirect page for each page of the built site, at the same path, plus a 404.html that sends any other path.

    python3 tools/docs/build_redirects.py --site site --pages gh-pages
"""

from __future__ import annotations

import argparse
import html
import json
import re
import shutil
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

# What publish-repos.yml owns, and what GitHub Pages needs.
KEEP = {".git", ".nojekyll", "apt", "rpm", "key.gpg", "install-apt.sh", "install-dnf.sh"}

# A checkout without these is not the branch that serves the packages, so nothing is removed from it. The folders apt and rpm
# are not in the list, because docs.yml does not download them.
REQUIRED = {"key.gpg", "install-apt.sh", "install-dnf.sh"}

PAGE = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Aqualink Automate has moved</title>
<link rel="canonical" href="{url}">
<script>location.replace({url_js} + location.search + location.hash);</script>
<noscript><meta http-equiv="refresh" content="0; url={url}"></noscript>
</head>
<body>
<p>This page is now at <a href="{url}">{url}</a>.</p>
</body>
</html>
"""

NOT_FOUND = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Aqualink Automate has moved</title>
<meta name="robots" content="noindex">
<script>
var path = location.pathname, base = {base_js};
if (!/^\\/(apt|rpm)\\//.test(path.slice(base.length - 1))) {{
  location.replace({url_js} + (path.indexOf(base) === 0 ? path.slice(base.length) : "") + location.search + location.hash);
}}
</script>
</head>
<body>
<p>This page is not here. The documentation is now at <a href="{url}">{url}</a>.</p>
</body>
</html>
"""


def site_url() -> str:
    text = (REPO_ROOT / "mkdocs.yml").read_text(encoding="utf-8")
    match = re.search(r"^site_url:\s*(\S+)\s*$", text, re.MULTILINE)
    if not match:
        raise SystemExit("mkdocs.yml has no site_url")
    return match.group(1).rstrip("/") + "/"


def build(site: Path, pages: Path, url: str) -> int:
    """Rewrite `pages` in place and return the number of redirect pages."""
    if not (site / "index.html").is_file():
        raise SystemExit(f"{site} has no index.html: build the site first")
    missing = sorted(name for name in REQUIRED if not (pages / name).exists())
    if missing:
        raise SystemExit(f"{pages} is not a checkout of gh-pages with the package repositories: no {', '.join(missing)}")

    for entry in pages.iterdir():
        if entry.name in KEEP:
            continue
        if entry.is_dir() and not entry.is_symlink():
            shutil.rmtree(entry)
        else:
            entry.unlink()

    count = 0
    for source in sorted(site.rglob("index.html")):
        folder = source.parent.relative_to(site)
        if folder.parts and folder.parts[0] in KEEP:
            raise SystemExit(f"the page {folder} has the name of a package repository file")
        target_url = url if not folder.parts else f"{url}{folder.as_posix()}/"
        target = pages / folder / "index.html"
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(PAGE.format(url=html.escape(target_url), url_js=json.dumps(target_url)), encoding="utf-8")
        count += 1

    # The path of the old site is the name of the repository, which is also the path of the new one.
    base = "/" + url.split("/", 3)[3]
    (pages / "404.html").write_text(
        NOT_FOUND.format(url=html.escape(url), url_js=json.dumps(url), base_js=json.dumps(base)), encoding="utf-8"
    )
    (pages / ".nojekyll").touch()
    return count


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--site", type=Path, required=True, help="the built site")
    parser.add_argument("--pages", type=Path, required=True, help="a checkout of gh-pages, changed in place")
    args = parser.parse_args()
    url = site_url()
    print(f"Wrote {build(args.site, args.pages, url)} redirect pages to {url}")


if __name__ == "__main__":
    main()
