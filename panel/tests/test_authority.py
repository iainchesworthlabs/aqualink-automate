"""The panel accepts the authority of a home network only after a person compared it, and keeps all other checks."""
import http.server
import importlib.util
import pathlib
import ssl
import subprocess
import sys
import threading

import pytest

SYSTEM = pathlib.Path(__file__).parent.parent / "system"
sys.dont_write_bytecode = True
sys.path.insert(0, str(SYSTEM))
import authority  # noqa: E402
import connection  # noqa: E402
from words import english  # noqa: E402


class App(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b'{"status":"ok","uptime_seconds":1}'
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


@pytest.fixture(scope="module")
def certificates(tmp_path_factory):
    """root signs middle, middle signs good, late (out of date) and other (a different name). alone signed itself."""
    folder = tmp_path_factory.mktemp("tls")

    def make(name, signer=None, days="30", names="IP:127.0.0.1", ca=False):
        (folder / "extra").write_text("basicConstraints=critical,CA:TRUE" if ca else "basicConstraints=critical,CA:FALSE\nsubjectAltName=" + names)
        subprocess.run(["openssl", "req", "-new", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-subj", "/O=Home/CN=" + name,
                        "-keyout", folder / (name + ".key"), "-out", folder / "request"], check=True, capture_output=True)
        by = ["-CA", folder / (signer + ".crt"), "-CAkey", folder / (signer + ".key"), "-CAcreateserial"] if signer else ["-signkey", folder / (name + ".key")]
        subprocess.run(["openssl", "x509", "-req", "-in", folder / "request", "-days", days, *by, "-extfile", folder / "extra",
                        "-out", folder / (name + ".crt")], check=True, capture_output=True)

    make("root", ca=True)
    make("middle", "root", ca=True)
    make("good", "middle")
    make("late", "middle", days="-1")
    make("other", "middle", names="DNS:other.example")
    make("alone")
    return folder


@pytest.fixture
def serve(certificates):
    servers = []

    def start(name, *more):
        chain = certificates / ("chain-" + "-".join((name, *more)))
        chain.write_text("".join((certificates / (each + ".crt")).read_text() for each in (name, *more)))
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), App)
        server.handle_error = lambda *_: None
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(chain, certificates / (name + ".key"))
        server.socket = context.wrap_socket(server.socket, server_side=True)
        threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.01}, daemon=True).start()
        servers.append(server)
        return "https://127.0.0.1:%d" % server.server_address[1]

    yield start
    for server in servers:
        server.shutdown()
        server.server_close()


@pytest.mark.parametrize("chain, name, is_authority", [
    (("good", "middle"), "middle", True), (("good", "middle", "root"), "root", True), (("alone",), "alone", False)])
def test_accept_the_offered_certificate(serve, certificates, chain, name, is_authority):
    address = serve(*chain)
    ok, text, _, offered = connection.look(address)
    assert not ok and "certificate" in english(text)
    assert (offered["name"], offered["authority"]) == (name, is_authority)
    printed = subprocess.run(["openssl", "x509", "-noout", "-fingerprint", "-sha256", "-in", certificates / (name + ".crt")],
                             capture_output=True, text=True).stdout
    assert offered["fingerprint"] == printed.strip().split("=")[1] and offered["until"]
    assert connection.look(address, offered["pem"]) == (True, "", address, None)


def test_the_other_checks_stay(serve):
    pem = connection.look(serve("good", "middle"))[3]["pem"]
    ok, text, _, offered = connection.look(serve("late", "middle"), pem)
    assert not ok and "out of date" in english(text) and offered is None
    ok, text, _, offered = connection.look(serve("other", "middle"), pem)
    assert not ok and "different" in english(text) and offered is None
    assert not connection.look(serve("alone"), pem)[0]


def test_a_server_that_does_not_send_its_authority(serve):
    ok, text, _, offered = connection.look(serve("good"))
    assert not ok and "complete chain" in english(text) and offered is None


def test_a_certificate_that_does_not_help_is_not_offered(serve):
    # The server sends an authority that did not sign its certificate.
    assert connection.look(serve("alone", "root"))[3] is None


def test_only_for_the_address_in_the_settings(certificates):
    pem = (certificates / "root.crt").read_text()
    settings = {"address": "https://pool.example/x", "authority": {"origin": "https://pool.example", "pem": pem, "name": "root"}}
    assert authority.current(settings) == pem
    assert authority.current(dict(settings, address="https://pool.example:8443")) is None
    assert authority.current(dict(settings, authority={"origin": "https://pool.example", "pem": "no certificate"})) is None
    assert authority.current({"address": ""}) is None


def test_the_list_for_the_browser(tmp_path):
    path = tmp_path / "all.crt"
    path.write_text("DEBIAN\n")
    assert authority.tell_browser("ONE\n", path=str(path))
    assert authority.tell_browser("TWO\n", path=str(path)) and not authority.tell_browser("TWO\n", path=str(path))
    assert path.read_text().startswith("DEBIAN\n") and path.read_text().endswith("TWO\n") and "ONE" not in path.read_text()
    assert authority.tell_browser(None, path=str(path)) and path.read_text() == "DEBIAN\n"
