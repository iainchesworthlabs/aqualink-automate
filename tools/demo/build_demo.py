#!/usr/bin/env python3
"""Assemble the browser demo: the web interface, the WebAssembly application and the parts of this folder.

    python3 tools/demo/build_demo.py [--output <folder>]

The output is a folder of static files that operates at any address. The web interface is that of assets/web without
changes, except in index.html: this script adds the notice and the scripts of the demo, and removes the installable-app
parts (manifest and service worker), which would make a browser offer the demo as an app. See docs/browser-demo.md.
"""

from __future__ import annotations

import argparse
import gzip
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WEB = ROOT / "assets" / "web"
PARTS = Path(__file__).resolve().parent

MODULE_FILES = ["aqualink-automate.js", "aqualink-automate.wasm"]
PART_FILES = ["page.js", "worker.js", "notice.css", "preferences.json", "schedules.json"]
NOT_IN_DEMO = shutil.ignore_patterns("sw.js", "pwa.js", "manifest.json", "api")

BASE_PATH_SCRIPT = '    <script src="scripts/base-path.js"></script>\n'

# The page must not be able to contact a server: the browser enforces it.
HEAD = """    <meta http-equiv="Content-Security-Policy" content="connect-src 'none'">
"""


class DemoError(Exception):
    """The web interface no longer has a part that this script changes."""


def replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise DemoError(f"assets/web/index.html must contain this once: {old.strip()!r}")
    return text.replace(old, new)


def demo_page(index: str, notice: str) -> str:
    """Return the page of the demo, made from the index.html of the web interface."""
    index = replace_once(index, BASE_PATH_SCRIPT, HEAD + BASE_PATH_SCRIPT + '    <script src="demo/page.js"></script>\n')
    index = replace_once(index, '    <link rel="manifest" href="/manifest.json">\n', "")
    index = replace_once(index, '    <script src="scripts/pwa.js"></script>\n', "")
    index = replace_once(index, "</head>\n", '    <link rel="stylesheet" href="demo/notice.css">\n</head>\n')
    return replace_once(index, '<body x-data="app()" x-init="init()">\n', f'<body x-data="app()" x-init="init()">\n{notice}')


def licences(libraries: Path) -> str:
    """Return the licence of the application, then those of the libraries in it. vcpkg installs one file for each library."""
    files = sorted(libraries.glob("wasm32-emscripten/share/*/copyright"))
    if not files:
        raise DemoError(f"{libraries} has no licences of libraries")

    parts = [(ROOT / "LICENSE.txt").read_text(encoding="utf-8")]
    parts += [f"{file.parent.name}\n\n{file.read_text(encoding='utf-8', errors='replace')}" for file in files]
    return f"\n{'=' * 80}\n\n".join(parts)


def build(module: Path, libraries: Path, output: Path) -> None:
    missing = [name for name in MODULE_FILES if not (module / name).is_file()]
    if missing:
        raise DemoError(f"{module} does not contain {', '.join(missing)}: build the preset build-emscripten first")

    licence_text = licences(libraries)

    if output.exists():
        if any(output.iterdir()) and not (output / "demo" / "worker.js").is_file():
            raise DemoError(f"{output} has files in it that are not a demo")
        shutil.rmtree(output)
    shutil.copytree(WEB, output, ignore=NOT_IN_DEMO)

    index = (WEB / "index.html").read_text(encoding="utf-8")
    notice = (PARTS / "notice.html").read_text(encoding="utf-8")
    (output / "index.html").write_text(demo_page(index, notice), encoding="utf-8", newline="\n")

    (output / "demo").mkdir()
    for name in PART_FILES:
        shutil.copy2(PARTS / name, output / "demo" / name)
    (output / "demo" / "LICENCES.txt").write_text(licence_text, encoding="utf-8", newline="\n")
    shutil.copy2(module / "aqualink-automate.js", output / "demo" / "aqualink-automate.js")
    # The website does not compress a file of this size, so worker.js unpacks it.
    # The name does not end with .gz, because a server can tell the browser to unpack such a file too.
    packed = gzip.compress((module / "aqualink-automate.wasm").read_bytes(), compresslevel=9, mtime=0)
    (output / "demo" / "aqualink-automate.wasm.packed").write_bytes(packed)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--module", type=Path, default=ROOT / "build" / "config-emscripten" / "src")
    parser.add_argument("--libraries", type=Path, default=ROOT / "build" / "config-emscripten" / "vcpkg_installed")
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "demo")
    arguments = parser.parse_args()

    try:
        build(arguments.module, arguments.libraries, arguments.output)
    except DemoError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    size = sum(path.stat().st_size for path in arguments.output.rglob("*") if path.is_file())
    print(f"The demo is in {arguments.output} ({size / 1_000_000:.1f} MB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
