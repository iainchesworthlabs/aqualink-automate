"""The panel keeps the light or dark colours of the web interface, and gives them to each page."""
import json
import pathlib
import re
import shutil
import subprocess
import sys

import pytest

SYSTEM = pathlib.Path(__file__).parent.parent / "system"
sys.dont_write_bytecode = True
sys.path.insert(0, str(SYSTEM))
import theme  # noqa: E402


def test_only_a_known_theme_counts():
    assert theme.current({}) == "" and theme.current({"theme": "blue"}) == "" and theme.current({"theme": "dark"}) == "dark"
    assert theme.read_message('{"theme": "light"}') == "light"
    for text in ('{"theme": "blue"}', '{"theme": 1}', '[]', '{"theme": "dark", "pairing": null}', '{"language": "de"}'):
        assert theme.read_message(text) is None


@pytest.mark.skipif(not shutil.which("node"), reason="needs Node.js")
@pytest.mark.parametrize("saved, stored, place, kept, sent", [
    ("dark", None, "http://pool.test", "dark", ["light"]),
    ("dark", "light", "http://pool.test", "light", ["light"]),
    ("", None, "http://pool.test", None, ["light"]),
    ("light", None, "http://pool.test", "light", []),
    ("dark", None, "http://127.0.0.1:9005", None, []),
])
def test_script_gives_the_theme_and_tells_a_change(saved, stored, place, kept, sent):
    program = """const store = {theme: %s}, sent = []; let changed = () => {}; globalThis.window = globalThis;
    globalThis.location = {origin: %s};
    globalThis.localStorage = {getItem: (name) => store[name], setItem: (name, value) => { store[name] = value; }};
    globalThis.document = {documentElement: {dataset: {}}};
    globalThis.matchMedia = () => ({matches: false});
    globalThis.MutationObserver = class { constructor(work) { changed = work; } observe() {} };
    window.webkit = {messageHandlers: {panel: {postMessage: (message) => sent.push(message.theme)}}};
    %s
    const first = document.documentElement.dataset.theme || ''; document.documentElement.dataset.theme = 'light'; changed(); changed();
    console.log(JSON.stringify([window.panelTheme, store.theme, sent, first]));""" % (json.dumps(stored), json.dumps(place), theme.script(saved))
    found = subprocess.run(["node", "-e", program], capture_output=True, text=True, check=True, timeout=30)
    assert json.loads(found.stdout) == ["light" if sent else saved, kept, sent, "" if place.endswith(":9005") else kept or "light"]


def test_each_colour_of_the_setup_page_has_a_light_and_a_dark_value():
    page = (SYSTEM / "panel.html").read_text(encoding="utf-8")
    dark, light = (re.search(selector + r" \{(.*)\}", page)[1] for selector in (r":root", r":root\[data-theme=light\]"))
    names = set(re.findall(r"var\((--\w+)\)", page)) - {"--state", "--font"}
    assert names and names == set(re.findall(r"(--\w+):", dark)) == set(re.findall(r"(--\w+):", light))
