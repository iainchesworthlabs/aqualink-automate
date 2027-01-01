"""Tests for the update file: what make-update.py writes, update.py accepts, and a changed file is refused."""
import http.client
import os
import pathlib
import re
import shutil
import socket
import subprocess
import sys
import time

import pytest

PANEL = pathlib.Path(__file__).parent.parent


def new_key(tmp_path, name):
    private, public = tmp_path / (name + ".pem"), tmp_path / (name + ".pub")
    subprocess.run(["openssl", "genpkey", "-algorithm", "ed25519", "-out", str(private)], check=True)
    subprocess.run(["openssl", "pkey", "-in", str(private), "-pubout", "-out", str(public)], check=True)
    return private, public


@pytest.fixture
def key(tmp_path):
    return new_key(tmp_path, "key")


def make(key, tmp_path, *parts):
    output = tmp_path / "file.upd"
    subprocess.run([sys.executable, "-I", str(PANEL / "image/make-update.py"), str(key), str(output), *parts], check=True)
    return output.read_bytes()


@pytest.fixture
def service(key, tmp_path):
    """Start update.py with its folders and its port changed, so that it does not need a panel."""
    started = []

    def start(test_system):
        with socket.socket() as free:
            free.bind(("127.0.0.1", 0))
            port = free.getsockname()[1]
        text = (PANEL / "system/update.py").read_text()
        text = text.replace("/opt/panel", str(tmp_path)).replace('LOGS = "/run/panel"', "LOGS = %r" % str(tmp_path))
        text, count = re.subn(r'\(\("", 8081\)', '(("127.0.0.1", %d)' % port, text)
        assert count == 1
        program = tmp_path / "update.py"
        program.write_text(text)
        (tmp_path / "update.pub").write_bytes(key[1].read_bytes())
        (tmp_path / "version").write_text("1.2.3\n")
        if test_system:
            (tmp_path / "test").touch()
        for name in ("slots.py", "language.py"):
            shutil.copy(PANEL / "system" / name, tmp_path)
        shutil.copytree(PANEL / "system" / "languages", tmp_path / "languages", dirs_exist_ok=True)
        started.append(subprocess.Popen([sys.executable, str(program), os.devnull, "a"], stdout=subprocess.DEVNULL))
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", port), 1).close()
                return port
            except OSError:
                time.sleep(0.05)
        raise AssertionError("update.py did not start")

    yield start
    for process in started:
        process.kill()
        process.wait()


def send(port, data=None, headers={}):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
    connection.request("PUT" if data is not None else "GET", "/", data, headers)
    answer = connection.getresponse()
    return answer.status, answer.read().decode()


def test_a_test_system_runs_a_signed_script(service, key, tmp_path):
    script = tmp_path / "script.sh"
    script.write_text("echo hello from slot $2\n")
    port = service(test_system=True)
    assert "1.2.3" in send(port)[1]
    status, text = send(port, make(key[0], tmp_path, "run=%s" % script))
    assert (status, text) == (200, "hello from slot a\nscript ended with 0\n")


def test_a_released_system_refuses_a_signed_script(service, key, tmp_path):
    script = tmp_path / "script.sh"
    script.write_text("touch %s\n" % (tmp_path / "ran"))
    status, text = send(service(test_system=False), make(key[0], tmp_path, "run=%s" % script))
    assert status == 400 and "does not accept" in text
    assert not (tmp_path / "ran").exists()


def test_a_changed_file_is_refused(service, key, tmp_path):
    script = tmp_path / "script.sh"
    script.write_text("touch %s\n" % (tmp_path / "ran"))
    port = service(test_system=True)
    good = make(key[0], tmp_path, "run=%s" % script)
    # A change in the list of parts, and then a change in the script itself.
    for changed, reason in ((good.replace(b'"run"', b'"ruN"'), "signature"), (good[:-2] + b"X\n", "checksum"), (b"x" * 200, "not an update file")):
        assert changed != good
        status, text = send(port, changed)
        assert status == 400 and reason in text
    assert not (tmp_path / "ran").exists()


def test_each_key_in_the_key_file_is_good(service, key, tmp_path):
    spare, stranger = new_key(tmp_path, "spare"), new_key(tmp_path, "stranger")
    key[1].write_text(key[1].read_text() + spare[1].read_text())
    script = tmp_path / "script.sh"
    script.write_text("echo hello\n")
    port = service(test_system=True)
    for private, expected in ((key[0], 200), (spare[0], 200), (stranger[0], 400)):
        assert send(port, make(private, tmp_path, "run=%s" % script))[0] == expected


def test_the_update_must_be_for_this_board_and_for_the_selected_version(service, key, tmp_path):
    script = tmp_path / "script.sh"
    script.write_text("echo hello\n")
    port = service(test_system=True)
    good, other = (make(key[0], tmp_path, "version=2.0.0", "board=" + board, "run=%s" % script) for board in ("p156w", "other"))
    old = make(key[0], tmp_path, "run=%s" % script)
    assert send(port, good)[0] == send(port, good, {"X-Version": "2.0.0"})[0] == send(port, old)[0] == 200
    for data, headers, reason in ((good, {"X-Version": "3.0.0"}, "different version"), (old, {"X-Version": "3.0.0"}, "different version"), (other, {}, "different panel")):
        status, text = send(port, data, headers)
        assert status == 400 and reason in text


def test_a_browser_gets_a_page_and_curl_gets_a_text(service):
    port = service(test_system=False)
    text = send(port, headers={"Accept": "text/html,*/*"})[1]
    assert "<input type=\"file\"" in text and "1.2.3" in text
    assert send(port, headers={"Accept": "*/*"})[1].startswith("Panel system 1.2.3, in slot a.")
