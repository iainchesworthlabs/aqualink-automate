#!/usr/bin/env python3
"""Check the built site before it is published: python3 tools/docs/check_site.py site

`zensical build --strict` checks the links between Markdown files. It does not see the links in the HTML of the product pages
and the templates, so this script checks the output:

  - the files that the company site reads, and the product pages, are there;
  - each link and each resource inside the site points to a file and an anchor that exist;
  - no page loads a script, style, font or picture from another site;
  - each page names its own address on iainchesworthlabs.com as the canonical one;
  - the sources of the theme are not in the output.
"""

from __future__ import annotations

import re
import sys
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urljoin, urlsplit

from build_redirects import site_url

REQUIRED = [
    "index.html",
    "support/index.html",
    "privacy/index.html",
    "INSTALL/index.html",
    "404.html",
    "sitemap.xml",
    "icl-app.json",
    "icon.svg",
    "theme.css",
]
FORBIDDEN = ["README.md", "partials", "landing.html", "main.html"]

# The browser demo, which docs.yml adds to the site after this check.
DEMO = "demo/"

# Attributes that make the browser fetch something, as opposed to links that a person follows.
LOADS = {("script", "src"), ("img", "src"), ("source", "src"), ("iframe", "src"), ("video", "src"), ("audio", "src")}
LOADING_RELS = {"stylesheet", "icon", "preload", "modulepreload", "manifest", "preconnect", "dns-prefetch"}


class Page(HTMLParser):
    def __init__(self) -> None:
        super().__init__()
        self.anchors: set[str] = set()
        self.links: list[str] = []
        self.loads: list[str] = []
        self.canonical: str | None = None

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        values = {name: value or "" for name, value in attrs}
        for name in ("id", "name"):
            if values.get(name):
                self.anchors.add(values[name])
        if tag == "link":
            rels = set(values.get("rel", "").split())
            if "canonical" in rels:
                self.canonical = values.get("href")
            elif rels & LOADING_RELS:
                self.loads.append(values.get("href", ""))
        elif tag == "a" and "href" in values:
            self.links.append(values["href"])
        for name, value in values.items():
            if (tag, name) in LOADS:
                self.loads.append(value)


def parse(path: Path) -> Page:
    page = Page()
    page.feed(path.read_text(encoding="utf-8"))
    return page


def check(site: Path, url: str) -> list[str]:
    problems = [f"{name} is missing" for name in REQUIRED if not (site / name).is_file()]
    problems += [f"{name} is a source of the theme and must not be published" for name in FORBIDDEN if (site / name).exists()]

    host = urlsplit(url).netloc
    base = urlsplit(url).path
    pages = {path: parse(path) for path in sorted(site.rglob("*.html"))}

    for path, page in pages.items():
        name = path.relative_to(site).as_posix()
        address = urljoin(url, name.removesuffix("index.html"))
        # 404.html is served for any address, so it has no address of its own.
        if name != "404.html" and page.canonical != address:
            problems.append(f"{name}: the canonical address is {page.canonical}, not {address}")

        for target in page.loads:
            parts = urlsplit(urljoin(address, target))
            if parts.scheme in ("http", "https") and parts.netloc != host:
                problems.append(f"{name}: loads {target} from another site")

        for target in page.links + page.loads:
            parts = urlsplit(urljoin(address, target))
            # Links to the rest of iainchesworthlabs.com (the header, the footer, /assets/) belong to icl-site.
            if parts.scheme not in ("http", "https") or parts.netloc != host or not parts.path.startswith(base):
                continue
            relative = unquote(parts.path[len(base) :])
            if relative.startswith(DEMO):
                continue
            file = site / relative
            if relative == "" or relative.endswith("/"):
                file = file / "index.html"
            if not file.is_file():
                problems.append(f"{name}: {target} does not exist")
            elif parts.fragment and file in pages and unquote(parts.fragment) not in pages[file].anchors:
                problems.append(f"{name}: {target} has no such anchor")

    for path in sorted(site.rglob("*.css")):
        for target in re.findall(r"""(?:url\(|@import\s+)["']?((?:https?:)?//[^"')\s]+)""", path.read_text(encoding="utf-8")):
            problems.append(f"{path.relative_to(site).as_posix()}: loads {target} from another site")
    return problems


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit("usage: check_site.py <built site>")
    site = Path(sys.argv[1])
    problems = check(site, site_url())
    for problem in problems:
        print(f"::error::{problem}")
    if problems:
        raise SystemExit(1)
    print(f"{len(list(site.rglob('*.html')))} pages checked, no problem found.")


if __name__ == "__main__":
    main()
