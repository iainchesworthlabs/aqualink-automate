"""A browser that drops its connection must not fill the log of the panel. Other errors stay visible."""
import importlib.util
import pathlib
import socket
import struct
import sys
import threading

import pytest

PROGRAM = pathlib.Path(__file__).parent.parent / "system" / "demo-server.py"


def load():
    spec = importlib.util.spec_from_file_location("demo_server", PROGRAM)
    sys.dont_write_bytecode = True
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def test_dropped_connection_is_not_logged(capfd):
    module = load()
    waiting = threading.Event()

    class Handler(module.Handler):
        def handle(self):
            waiting.set()
            super().handle()

    server = module.Server(("127.0.0.1", 0), Handler)
    server.daemon_threads = False
    threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.01}).start()
    client = socket.create_connection(server.server_address)
    client.sendall(b"GET /")
    assert waiting.wait(5)
    # Linger time 0: close with a reset, as a browser that is stopped does.
    client.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
    client.close()
    server.shutdown()
    server.server_close()
    assert capfd.readouterr().err == ""


@pytest.mark.parametrize("error, logged", [(BrokenPipeError(), False), (ValueError("wrong"), True)])
def test_only_connection_errors_are_hidden(capfd, error, logged):
    server = load().Server(("127.0.0.1", 0), None)
    try:
        raise error
    except Exception:
        server.handle_error(None, ("127.0.0.1", 1))
    server.server_close()
    assert ("Traceback" in capfd.readouterr().err) == logged
