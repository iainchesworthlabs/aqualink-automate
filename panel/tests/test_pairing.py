"""The key of an approved panel must stay with the one address that it belongs to."""
import importlib.util
import json
import pathlib
import shutil
import subprocess
import sys

import pytest

PROGRAM = pathlib.Path(__file__).parent.parent / "system" / "pairing.py"
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("pairing", PROGRAM)
pairing = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pairing)
KEY = "aak_0123456789abcdef"


@pytest.mark.parametrize("address, expected", [
    ("http://Pool.local:8099/index.html", "http://pool.local:8099"), ("http://pool:80/", "http://pool"),
    ("https://pool:443", "https://pool"), ("https://pool:80", "https://pool:80"), ("http://[fe80::1]:8099/", "http://[fe80::1]:8099"),
    ("http://user@pool:8099/", "http://pool:8099"), ("file:///etc/passwd", ""), ("http://pool:x/", ""), ("", ""), (None, "")])
def test_origin_is_the_one_of_the_browser(address, expected):
    assert pairing.origin(address) == expected


@pytest.mark.parametrize("text", ['{}', '[]', 'null', '{"pairing": 1}', '{"pairing": ""}', '{"pairing": "aak_xyz"}',
                                  '{"pairing": "aak_12\\n"}', 'undefined'])
def test_wrong_message_is_refused(text):
    with pytest.raises(ValueError):
        pairing.read_message(text)


def test_message_gives_the_key_or_none():
    assert pairing.read_message(json.dumps({"pairing": KEY})) == KEY
    assert pairing.read_message('{"pairing": null}') is None


def test_page_can_open_the_setup():
    assert pairing.opens_setup('{"setup": true}')
    assert not pairing.opens_setup('{"setup": "http://other"}')
    assert not pairing.opens_setup('{"pairing": null}')


def test_key_is_kept_only_for_the_address_in_the_settings():
    settings = {"address": "http://pool:8099"}
    assert pairing.change(settings, "http://other:8099/", KEY) == (False, False)
    assert pairing.change({}, "http://127.0.0.1:9004/index.html", KEY) == (False, False)
    assert pairing.change(settings, "http://pool:8099/#simple", KEY) == (True, True)
    assert pairing.change(settings, "http://pool:8099/", KEY) == (True, False)
    assert pairing.current(settings) == {"origin": "http://pool:8099", "key": KEY}
    assert pairing.change(settings, "http://pool:8099/", None) == (True, True)
    assert "pairing" not in settings


def test_a_different_server_drops_the_key():
    settings = {"address": "http://pool:8099"}
    pairing.change(settings, "http://pool:8099/", KEY)
    pairing.set_address(settings, "http://pool:8099/index.html")
    assert pairing.current(settings)
    pairing.set_address(settings, "http://pool:8080")
    assert "pairing" not in settings
    settings.update(address="", pairing={"origin": "", "key": KEY})
    assert pairing.current(settings) == {}


@pytest.mark.skipif(not shutil.which("node"), reason="needs Node.js")
@pytest.mark.parametrize("saved, place, expected", [
    ({"origin": "http://pool:8099", "key": KEY}, "http://pool:8099", KEY),
    ({"origin": "http://pool:8099", "key": KEY}, "http://other", None), ({}, "http://pool:8099", None)])
def test_script_gives_the_key_only_to_its_address(saved, place, expected):
    program = """const store = {aqualink_panel_key: 'old'};
    globalThis.localStorage = {setItem: (name, value) => { store[name] = value; }, removeItem: (name) => { delete store[name]; }};
    globalThis.location = {origin: %s};
    %s
    console.log(JSON.stringify(store.aqualink_panel_key ?? null));""" % (json.dumps(place), pairing.script(saved))
    found = subprocess.run(["node", "-e", program], capture_output=True, text=True, check=True, timeout=30)
    assert json.loads(found.stdout) == expected
