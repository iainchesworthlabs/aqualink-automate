"""The setup page must say why there is no connection, or a person cannot correct the address."""
import http.server
import importlib.util
import pathlib
import socket
import ssl
import subprocess
import sys
import threading
import time

import pytest

SYSTEM = pathlib.Path(__file__).parent.parent / "system"
sys.dont_write_bytecode = True
sys.path.insert(0, str(SYSTEM))
spec = importlib.util.spec_from_file_location("connection", SYSTEM / "connection.py")
connection = importlib.util.module_from_spec(spec)
spec.loader.exec_module(connection)
from words import english  # noqa: E402


class App(http.server.BaseHTTPRequestHandler):
    status, body, go = 200, b'{"status":"ok","uptime_seconds":1}', None

    def do_GET(self):
        self.send_response(302 if self.go else self.status)
        if self.go:
            self.send_header("Location", self.go + self.path)
        self.send_header("Content-Length", "0" if self.go else str(len(self.body)))
        self.end_headers()
        if not self.go:
            self.wfile.write(self.body)

    def log_message(self, *arguments):
        pass


@pytest.fixture
def serve():
    servers = []

    def start(certificate=None, **values):
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), type("Handler", (App,), values))
        server.handle_error = lambda *_: None
        if certificate:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(certificate)
            server.socket = context.wrap_socket(server.socket, server_side=True)
        threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.01}, daemon=True).start()
        servers.append(server)
        return "127.0.0.1:%d" % server.server_address[1]

    yield start
    for server in servers:
        server.shutdown()
        server.server_close()


@pytest.fixture(scope="module")
def certificate(tmp_path_factory):
    path = tmp_path_factory.mktemp("tls") / "both.pem"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=localhost", "-addext",
                    "subjectAltName=IP:127.0.0.1", "-keyout", path, "-out", str(path) + ".crt"], check=True, capture_output=True)
    path.write_text(path.read_text() + pathlib.Path(str(path) + ".crt").read_text())
    return str(path)


def test_an_answer_is_correct(serve):
    address = "http://" + serve()
    assert connection.look(address) == (True, "", address, None)


@pytest.mark.parametrize("status, ok", [(401, True), (403, True), (404, False), (503, False)])
def test_status(serve, status, ok):
    found = connection.look("http://" + serve(status=status))
    assert found[0] is ok and (ok or str(status) in english(found[1]))


def test_refused_port():
    with socket.socket() as free:
        free.bind(("127.0.0.1", 0))
        port = free.getsockname()[1]
    ok, text, *_ = connection.look("http://127.0.0.1:%d" % port)
    assert not ok and "nothing answers on port %d" % port in english(text)


def test_name_that_does_not_exist():
    ok, text, *_ = connection.look("http://no-such-name.invalid:8099")
    assert not ok and "no-such-name.invalid was not found" in english(text)


def test_no_answer():
    assert "does not answer on port 8099" in english(connection.reason(TimeoutError(), "http://192.0.2.1:8099"))


def test_certificate_that_the_panel_does_not_trust(serve, certificate):
    ok, text, *_ = connection.look("https://" + serve(certificate))
    assert not ok and "self-signed" in english(text)


def test_wrong_choice_of_http_and_https(serve, certificate):
    ok, text, *_ = connection.look("https://" + serve())
    assert not ok and "Select http." in english(text)
    ok, text, *_ = connection.look("http://" + serve(certificate))
    assert not ok and "select https" in english(text)


def test_address_of_a_redirect_is_kept(serve):
    other = "http://" + serve()
    assert connection.look("http://" + serve(go=other) + "/index.html") == (True, "", other + "/index.html", None)


def test_checker_does_not_wait_for_a_slow_name_server():
    end = threading.Event()

    def slow(address, pem):
        end.wait(5)
        return True, "", address, None

    checker = connection.Checker(slow)
    begin = time.monotonic()
    assert checker.ask("http://pool", wait=0.05) == connection.CHECKING
    assert time.monotonic() - begin < 1
    end.set()
    assert checker.ask("http://pool")["ok"]
