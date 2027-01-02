"""The panel tells Aqualink Automate its version, and installs a version when a person asks for that there."""
import http.server
import io
import json
import pathlib
import sys
import threading
import urllib.error

import pytest

PANEL = pathlib.Path(__file__).parent.parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(PANEL / "system"))
import reporting  # noqa: E402
import upgrade  # noqa: E402


class Upgrader:
    def __init__(self, problem=""):
        self.phase, self.problem, self.asked = "idle", problem, []

    def state(self):
        return {"present": "1.0.0", "phase": self.phase, "percent": 0, "problem": self.problem, "looked": True, "offer": ""}

    def install_from_release(self, version):
        self.asked.append(version)
        self.phase = "looking"


def reporter(answer, upgrader, returned=False, target=("http://app/", "key", None)):
    sent = []

    def send(address, body, key, pem):
        sent.append((address, body, key, pem))
        if isinstance(answer, Exception):
            raise answer
        return answer
    return reporting.Reporter("ab" * 16, upgrader, lambda: returned, lambda: target, send), sent


def test_one_request_starts_one_installation():
    upgrader = Upgrader()
    panel, sent = reporter({"upgrade": {"request": "7", "version": "1.0.1"}}, upgrader)
    assert panel.turn() == reporting.OFTEN and panel.turn() == reporting.OFTEN
    assert upgrader.asked == ["1.0.1"]
    assert [body["handled"] for _, body, *_ in sent] == ["", "7"] and sent[1][1]["phase"] == "looking"


@pytest.mark.parametrize("problem, returned, expected", [("", False, ""), ("upgrade.failed", True, "failed"), ("", True, "returned")])
def test_the_report_has_the_problem(problem, returned, expected):
    panel, sent = reporter({"upgrade": None}, Upgrader(problem), returned)
    assert panel.turn() == reporting.SELDOM and sent[0][1]["problem"] == expected


@pytest.mark.parametrize("answer, wait", [
    (OSError(), reporting.SELDOM), (ValueError(), reporting.SELDOM), ([], reporting.SELDOM), ({"upgrade": {"request": "x"}}, reporting.SELDOM),
    (urllib.error.HTTPError("", 404, "", {}, None), reporting.MISSING), (urllib.error.HTTPError("", 403, "", {}, None), reporting.SELDOM)])
def test_other_answers_start_nothing(answer, wait):
    upgrader = Upgrader()
    assert reporter(answer, upgrader)[0].turn() == wait and not upgrader.asked


def test_without_an_application_the_panel_sends_nothing():
    panel, sent = reporter({}, Upgrader(), target=None)
    assert panel.turn() == reporting.SELDOM and not sent


def test_the_key_goes_only_to_the_address_in_the_settings():
    seen = []

    class App(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            seen.append((self.path, self.headers["Authorization"], self.headers["X-Requested-With"]))
            self.rfile.read(int(self.headers["Content-Length"]))
            self.send_response(302 if self.path.startswith("/other/") else 200)
            self.send_header("Location", "/stolen")
            self.end_headers()
            self.wfile.write(b'{"upgrade": null}')

        do_GET = do_POST

        def log_message(self, *_):
            pass
    server = http.server.HTTPServer(("127.0.0.1", 0), App)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    address = "http://127.0.0.1:%d/" % server.server_port
    assert reporting.send(address, {}, "aak_1") == {"upgrade": None}
    with pytest.raises(urllib.error.HTTPError):
        reporting.send(address + "other/", {}, "aak_1")
    assert seen == [("/api/wall-panels/report", "Bearer aak_1", "aqualink-panel"), ("/other/api/wall-panels/report", "Bearer aak_1", "aqualink-panel")]
    server.shutdown()


@pytest.mark.parametrize("version, problem", [("1.0.1-rc.2", ""), ("1.0.0-rc.1", "upgrade.changed"), ("1.0.0", "upgrade.changed"), ("../x", "upgrade.changed"), ("9.9.9", "upgrade.changed")])
def test_only_a_newer_release_is_installed(monkeypatch, version, problem):
    def fetch(address):
        name = address.rpartition("/v")[2]
        if name == "9.9.9":
            raise urllib.error.HTTPError(address, 404, "", {}, None)
        file = upgrade.NAME % name
        return io.BytesIO(json.dumps({"tag_name": "v" + name, "assets": [{"name": file, "size": 7, "browser_download_url": upgrade.FILES + file}]}).encode())
    done, got = threading.Event(), []
    monkeypatch.setattr(upgrade, "fetch", fetch)
    upgrader = upgrade.Upgrade("1.0.0", lambda: False, lambda: False, lambda _: done.set())
    monkeypatch.setattr(upgrader, "get", lambda offer: (got.append(offer["version"]), done.set()))
    assert upgrader.install_from_release(version) and done.wait(5)
    for thread in threading.enumerate():
        if thread is not threading.current_thread() and thread.name.startswith("Thread"):
            thread.join(0.2)
    assert upgrader.problem == problem and got == ([] if problem else [version])
