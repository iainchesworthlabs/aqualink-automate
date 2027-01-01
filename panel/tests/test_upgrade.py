"""A new version comes from GitHub to the other system on the card, and only a complete and correct one can start."""
import hashlib
import http.server
import io
import pathlib
import sys
import threading
import time

import pytest

PANEL = pathlib.Path(__file__).parent.parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(PANEL / "system"))
import slots  # noqa: E402
import upgrade  # noqa: E402


def release(version, **more):
    name = upgrade.NAME % version
    return dict({"tag_name": "v" + version, "draft": False, "assets": [{"name": name, "size": 7, "browser_download_url": "%sv%s/%s" % (upgrade.FILES, version, name)}]}, **more)


def test_versions_have_the_correct_order():
    versions = ["0.17.9", "0.18.0-beta.5", "0.18.0-rc.2", "0.18.0-rc.10", "0.18.0", "0.18.1-rc.1", "0.18.1", "0.19.0", "1.0.0"]
    assert sorted(reversed(versions), key=upgrade.order) == versions
    assert upgrade.order("dev") is None and upgrade.order("0.18") is None


def test_the_newest_suitable_version_is_offered():
    releases = [release("0.18.0-rc.10"), release("0.18.0"), release("0.19.0-rc.1"), release("0.18.2", assets=[]), release("0.20.0", draft=True), {"tag_name": "x"}]

    def offer(present, tests):
        found = upgrade.newest(releases, present, tests)
        return found and found["version"]
    assert offer("0.18.0-rc.9", False) == "0.18.0" and offer("0.18.0-rc.9", True) == "0.19.0-rc.1"
    assert offer("0.18.0", False) is None and offer("0.19.0-rc.1", True) is None and offer("0.19.0", True) is None
    strange = release("9.0.0")
    strange["assets"][0]["browser_download_url"] = "https://example.com/" + upgrade.NAME % "9.0.0"
    assert upgrade.newest([strange], "0.18.0", True) is None


class Answer(io.BytesIO):
    status = 206


def test_a_download_continues_after_a_fault():
    data, asked, told = bytes(range(200)), [], []

    def get(_, start):
        asked.append(start)
        if len(asked) == 2:
            raise OSError("no network")
        return Answer(data[start:start + 90])
    source = upgrade.Download("address", len(data), told.append, get, lambda _: None)
    assert b"".join(iter(lambda: source.read(40), b"")) == data
    assert asked[:3] == [0, 90, 90] and told[-1] == len(data)


def test_a_download_ends_when_the_network_does_not_come_back():
    def get(*_):
        raise OSError("no network")
    with pytest.raises(OSError):
        upgrade.Download("address", 5, print, get, lambda _: None).read(5)


def wait(upgrader):
    for _ in range(200):
        if upgrader.phase in ("idle", "restarting"):
            return upgrader.state()
        time.sleep(0.02)
    raise AssertionError(upgrader.state())


@pytest.mark.parametrize("status, phase, problem", [(200, "restarting", ""), (400, "idle", "upgrade.failed")])
def test_the_file_goes_to_the_installer(monkeypatch, status, phase, problem):
    data, got = b"a system", {}

    class Installer(http.server.BaseHTTPRequestHandler):
        def do_PUT(self):
            got.update(version=self.headers["X-Version"], data=self.rfile.read(int(self.headers["Content-Length"])))
            self.send_response(status)
            self.end_headers()

        def log_message(self, *_):
            pass
    server = http.server.HTTPServer(("127.0.0.1", 0), Installer)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    monkeypatch.setattr(upgrade, "INSTALLER", server.server_address)
    monkeypatch.setattr(upgrade.Download.__init__, "__defaults__", (lambda _, start: Answer(data[start:]), lambda _: None))
    upgrader = upgrade.Upgrade("1.0.0", lambda: False, lambda: True, lambda _: None)
    upgrader.offer = {"version": "1.0.1", "address": "x", "size": len(data)}
    assert not upgrader.install("1.0.2")
    assert upgrader.install("1.0.1")
    state = wait(upgrader)
    assert (state["phase"], state["problem"]) == (phase, problem) and got == {"version": "1.0.1", "data": data}
    server.shutdown()


def test_a_fault_of_the_search_shows_and_the_next_search_is_possible(monkeypatch):
    def fetch(*_):
        raise OSError("no network")
    monkeypatch.setattr(upgrade, "fetch", fetch)
    upgrader = upgrade.Upgrade("1.0.0", lambda: False, lambda: True, lambda _: None)
    assert upgrader.look() and wait(upgrader)["problem"] == "upgrade.no_answer" and upgrader.look()


@pytest.mark.parametrize("size", [100, slots.HEAD, slots.HEAD + 1, 3 * slots.CHUNK + 5])
def test_a_system_is_written_completely(tmp_path, size):
    image = bytes(index * 7 % 251 for index in range(1000)) * (size // 1000 + 1)
    image, path = image[:size], tmp_path / "disk"
    path.write_bytes(b"old" * slots.CHUNK * 2)
    with open(path, "r+b", buffering=0) as disk:
        slots.write(disk, io.BytesIO(image), size, hashlib.sha256(image).hexdigest())
    assert path.read_bytes()[:size] == image


@pytest.mark.parametrize("fault", ["short", "changed"])
def test_an_incomplete_or_changed_system_cannot_start(tmp_path, fault):
    image, path = b"hsqs" + bytes(3 * slots.CHUNK), tmp_path / "disk"
    path.write_bytes(b"hsqs" + b"old" * slots.CHUNK * 2)
    data = image[:-9] if fault == "short" else image[:-1] + b"x"
    with open(path, "r+b", buffering=0) as disk, pytest.raises(slots.Refused):
        slots.write(disk, io.BytesIO(data), len(image), hashlib.sha256(image).hexdigest())
    assert path.read_bytes()[:slots.HEAD] == bytes(slots.HEAD)


def test_a_person_can_stop_the_daily_search(monkeypatch):
    asked = []
    monkeypatch.setattr(upgrade, "fetch", lambda address: asked.append(address) or io.BytesIO(b"[]"))
    upgrader = upgrade.Upgrade("1.0.0", lambda: False, lambda: False, lambda _: None)
    assert not upgrader.look(now=False) and not asked
    assert upgrader.look() and wait(upgrader)["looked"] and len(asked) == 1
