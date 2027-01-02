"""Tracy operates only when its setting is on, and the programs operate the same without it."""
import ctypes
import http.server
import json
import pathlib
import subprocess
import sys
import threading
import urllib.request

PANEL = pathlib.Path(__file__).parent.parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(PANEL / "system"))
import tracing  # noqa: E402


def test_without_the_client_nothing_happens():
    assert tracing.tracy is None and tracing.load("/no/such/file") is None
    with tracing.zone("test"):
        tracing.plot("plot", 1)
        tracing.say("words")
        tracing.thread("thread")
        tracing.frame()
        tracing.start("browser")


def test_only_the_events_of_the_page_count():
    page = tracing.Page()
    assert page.message({"trace": {"kind": "page: touch", "name": "touch"}})
    assert not any(page.message(data) for data in ({"pairing": None}, {"trace": 1}, [], "trace"))
    assert not page.kinds


def test_the_load_of_this_program_is_visible():
    cpu, memory, _ = tracing.Processes().read()[pathlib.Path("/proc/self/comm").read_text().strip()]
    assert cpu >= 0 and memory > 1


def test_each_system_has_the_client_but_a_release_does_not_load_it():
    """Without the setting, only a test system uses Tracy. See `start`."""
    start = (PANEL / "system" / "start").read_text(encoding="utf-8")
    lines = start[start.index("trace=\n"):start.index("if [ \"$wanted\"")]
    for content, test, wanted in (('{"tracy": true}', False, True), ('{"tracy": false}', True, False), ("{}", False, False), ("{}", True, True),
                                  (json.dumps({"wifi": {"ssid": '"tracy": true'}}), False, False)):
        script = "on_card() { shift 3; printf %%s \"$CARD\" | grep -oE '\"tracy\": (true|false)'; }\n%s\n[ \"$wanted\" = '\"tracy\": true' ]"
        script %= lines.replace("-e /opt/panel/test", '-n "$TEST"')
        found = subprocess.run(["sh", "-c", script], env={"CARD": content, "TEST": "1" if test else "", "PATH": "/usr/bin:/bin"})
        assert (found.returncode == 0) == wanted, (content, test)


def test_a_profiler_cannot_ask_for_files():
    assert "-DTRACY_NO_CODE_TRANSFER" in (PANEL / "tracy" / "build.sh").read_text(encoding="utf-8")


def test_the_zone_has_the_same_form_as_in_the_client():
    """With a different form, no zone ends, and Tracy shows none of them."""
    assert "-DTRACY_ON_DEMAND" in (PANEL / "tracy" / "build.sh").read_text(encoding="utf-8")
    assert ctypes.sizeof(tracing.Zone) == 16


def test_requests_use_the_same_threads():
    """With Tracy, each thread that ends keeps memory."""
    used = set()

    class Page(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            used.add(threading.current_thread().name)
            self.send_response(204)
            self.end_headers()

        def log_message(self, *_):
            pass

    server = tracing.Server(("127.0.0.1", 0), Page, threads=3)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    for _ in range(20):
        urllib.request.urlopen("http://127.0.0.1:%d/" % server.server_port, timeout=5).close()
    server.shutdown()
    server.server_close()
    assert 1 <= len(used) <= 3
