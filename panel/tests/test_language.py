"""Each language needs each text, and the panel gives its language to the web interface."""
import json
import pathlib
import re
import shutil
import subprocess
import sys

import pytest

PANEL = pathlib.Path(__file__).parent.parent
SYSTEM = PANEL / "system"
sys.dont_write_bytecode = True
sys.path.insert(0, str(SYSTEM))
import language  # noqa: E402

TEXTS = {code: json.loads((SYSTEM / "languages" / (code + ".json")).read_text(encoding="utf-8")) for code in language.known()}
PAGE = (SYSTEM / "panel.html").read_text(encoding="utf-8")


@pytest.mark.parametrize("code", TEXTS)
def test_each_language_has_each_text_and_its_values(code):
    values = {key: sorted(re.findall(r"\{\w+\}", text)) for key, text in TEXTS["en"].items()}
    assert {key: sorted(re.findall(r"\{\w+\}", text)) for key, text in TEXTS[code].items()} == values
    assert all(text.strip() for text in TEXTS[code].values())


def test_the_page_and_the_web_interface_have_the_same_languages():
    entries = re.findall(r"\{ code: '(\w+)', name: '([^']+)', dir: '(\w+)'", (PANEL.parent / "assets/web/scripts/i18n.js").read_text(encoding="utf-8"))
    assert entries and sorted(code for code, *_ in entries) == language.known()
    names = re.search(r"const LANGUAGES = \{(.*)\};", PAGE)[1]
    assert re.findall(r"(\w+): '([^']+)'", names) == [(code, name) for code, name, _ in entries]
    right_to_left = re.search(r"const RIGHT_TO_LEFT = \[(.*)\];", PAGE)[1]
    assert re.findall(r"\w+", right_to_left) == [code for code, _, direction in entries if direction == "rtl"]


def test_each_text_exists_and_is_in_use():
    source = "\n".join((SYSTEM / name).read_text(encoding="utf-8") for name in ("panel.html", "panel.py", "connection.py", "kiosk.py", "upgrade.py", "update.py"))
    names = "|".join(sorted({key.split(".")[0] for key in TEXTS["en"]}))
    used = set(re.findall(r"['\"`]((?:%s)\.\w+)['\"`]" % names, source))
    used |= {"problem." + name for name in re.findall(r'say\("(\w+)"', source) if not name.endswith("_")}
    used |= {key for key in TEXTS["en"] if key.startswith(("problem.certificate_", "position.", "region.")) or re.match(r"wifi\.(strong|medium|weak)", key)}
    assert used == set(TEXTS["en"])


def test_only_a_known_language_counts():
    assert language.current({}) == "" and language.current({"language": "xx"}) == "" and language.current({"language": "de"}) == "de"
    assert language.read_message('{"language": "ja"}') == "ja"
    for text in ('{"language": "xx"}', '{"language": 1}', '{"language": "../en"}', '{"pairing": null}', '[]', '{"language": "de", "pairing": null}'):
        assert language.read_message(text) is None


@pytest.mark.skipif(not shutil.which("node"), reason="needs Node.js")
@pytest.mark.parametrize("code, kept", [("de", "de"), ("", "fr")])
def test_script_gives_the_language_to_the_page(code, kept):
    program = """const store = {locale: 'fr'}; globalThis.window = globalThis;
    globalThis.localStorage = {setItem: (name, value) => { store[name] = value; }};
    %s
    console.log(JSON.stringify([window.panelLanguage, store.locale]));""" % language.script(code)
    found = subprocess.run(["node", "-e", program], capture_output=True, text=True, check=True, timeout=30)
    assert json.loads(found.stdout) == [code, kept]
