#!/usr/bin/python3
"""Take a signed update for this panel over the home network, on port 8081.

An update file has a short header, a list of its parts (JSON), an Ed25519 signature of that list, and
then the parts. Nothing is used before the signature and the checksum of a part are correct:

  system  a new system image. It goes to the system partition that is not in use, and the panel starts it
          as a trial. If it does not start correctly two times, the old system comes back.
          The list also has the version and the board of the system.
  run     a shell script for a test. Its output is the answer. Only a test system accepts this part.

usage: update.py <log partition> <letter of the running system>
"""
import html
import http.server
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading

import language
import slots
from slots import Refused, copy, partition

MAGIC = b"AQPANEL1"
KEY = "/opt/panel/update.pub"
TEST = "/opt/panel/test"
LOGS = "/run/panel"
BOARD = "p156w"  # The first updates do not name a board, because there was only this one.
SETTINGS = "/run/panel-private/settings.json"
# For a person with a computer and no command line. Another web page cannot send a file here, because this service gives
# no permission for that, and it accepts only signed files in any case.
PAGE = """<!DOCTYPE html>
<html lang="%(language)s" dir="auto"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>%(title)s</title>
<style>:root { color-scheme: light dark; } body { max-width: 640px; margin: 40px auto; padding: 0 20px; font: 18px/1.5 system-ui, sans-serif; }
button, input { font: inherit; min-height: 44px; } progress { width: 100%%; height: 14px; } .bad { color: light-dark(#a34a00, #f2b56b); }</style>
<h1>%(title)s</h1><p>%(present)s: %(version)s</p><p>%(help)s <a href="https://github.com/iainchesworthlabs/aqualink-automate/releases" target="_blank" rel="noopener">%(releases)s</a></p>
<form><p><input type="file" accept=".upd" required> <button>%(send)s</button></p></form><progress max="100" value="0" hidden></progress><p id="answer" role="status"></p>
<script>
const form = document.forms[0], [file, button] = form, bar = document.querySelector('progress'), answer = document.getElementById('answer'), words = %(words)s;
form.onsubmit = (event) => {
  event.preventDefault();
  const sent = new XMLHttpRequest();
  const end = (good, reason) => { bar.hidden = true; button.disabled = good; answer.textContent = good ? words.restarting : `${words.refused} ${reason}`; answer.className = good ? '' : 'bad'; };
  sent.upload.onprogress = ({ loaded, total }) => { bar.value = 100 * loaded / total; if (loaded === total) { bar.removeAttribute('value'); answer.textContent = words.checking; } };
  sent.onload = () => end(sent.status === 200, sent.responseText.replace('REFUSED: ', '')); sent.onerror = () => end(false, '');
  button.disabled = true; bar.hidden = false; answer.textContent = ''; answer.className = '';
  sent.open('PUT', '/'); sent.send(file.files[0]);
};
</script></html>
"""
log_part, running = sys.argv[1:3]
busy = threading.Lock()


def signed(text, signature):
    """Check the signature. The key file can hold more than one key, such as a spare one."""
    with open(KEY) as file:
        keys = re.findall("-----BEGIN PUBLIC KEY-----.*?-----END PUBLIC KEY-----\n", file.read(), re.S)
    with tempfile.TemporaryDirectory() as folder:
        def write(name, data):
            with open(os.path.join(folder, name), "wb") as file:
                file.write(data)

        write("text", text)
        write("signature", signature)
        for key in keys:
            write("key", key.encode())
            if subprocess.run(["openssl", "pkeyutl", "-verify", "-pubin", "-inkey", folder + "/key", "-rawin",
                               "-in", folder + "/text", "-sigfile", folder + "/signature"],
                              capture_output=True).returncode == 0:
                return True
    return False


def install(source, part):
    other = slots.other(running)
    device = partition("system-" + other)
    with open("/sys/class/block/%s/size" % os.path.basename(device)) as file:
        if part["size"] > int(file.read()) * 512:
            raise Refused("The new system is too large.")
    # From here the other system is not complete, so a trial of it must not start.
    on_card("rm -f /mnt/log/trial.txt")
    slots.make_writable(device)
    with open(device, "r+b", buffering=0) as disk:
        slots.write(disk, source, part["size"], part["sha256"])
    on_card("echo '%s 0' > /mnt/log/trial.txt" % other)
    return other


def on_card(command):
    """Run a command with the log partition mounted. The lock keeps the log writer away."""
    subprocess.run(["flock", LOGS + ".lock", "sh", "-c",
                    "mount -t vfat -o sync %s /mnt/log && { %s; umount /mnt/log; }" % (log_part, command)], check=True)


def page(version):
    """Return the page for a computer, in the language of the panel."""
    try:
        with open(SETTINGS) as file:
            code = language.current(json.load(file))
    except (OSError, ValueError, AttributeError):
        code = ""
    texts = {"title": "upgrade.file_title", "present": "upgrade.present", "help": "upgrade.file_help", "releases": "upgrade.file_releases", "send": "upgrade.file_send"}
    words = {"restarting": "upgrade.restarting_help", "refused": "upgrade.file_refused", "checking": "upgrade.checking"}
    return PAGE % dict({name: html.escape(language.text(code, key)) for name, key in texts.items()}, version=html.escape(version), language=code or "en",
                       words=json.dumps({name: language.text(code, key) for name, key in words.items()}))


class Handler(http.server.BaseHTTPRequestHandler):
    timeout = 60

    def answer(self, status, text, kind="text/plain"):
        body = (text.rstrip("\n") + "\n").encode()
        self.send_response(status)
        self.send_header("Content-Type", kind + "; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        with open("/opt/panel/version") as file:
            version = file.read().strip()
        # curl and the scripts get the short text.
        if "text/html" in self.headers.get("Accept", ""):
            return self.answer(200, page(version), "text/html")
        self.answer(200, "Panel system %s, in slot %s. Send a signed update here with PUT." % (version, running))

    def do_PUT(self):
        if not busy.acquire(blocking=False):
            return self.answer(409, "Another update is in progress.")
        try:
            (restart, text), status = self.update(), 200
        except (Refused, OSError, ValueError, KeyError, struct.error, subprocess.SubprocessError) as error:
            restart, text, status = False, "REFUSED: %s" % error, 400
        finally:
            busy.release()
        # Only now, because the client can send the next update as soon as it has the answer.
        self.answer(status, text)
        print(text, flush=True)
        if restart:
            subprocess.Popen(["sh", "-c", "sleep 2; sync; exec /opt/panel/restart"])

    def update(self):
        head = self.rfile.read(12)
        if len(head) != 12 or head[:8] != MAGIC:
            raise Refused("This is not an update file.")
        length = struct.unpack("<I", head[8:])[0]
        if not 0 < length <= 65536:
            raise Refused("The list of parts has a wrong size.")
        text, signature = self.rfile.read(length), self.rfile.read(64)
        if not signed(text, signature):
            raise Refused("The signature is not correct.")
        update = json.loads(text)
        if update.get("board", BOARD) != BOARD:
            raise Refused("This update is for a different panel.")
        # panel.py tells which version the person selected, so that nobody can send an old system in its place.
        wanted = self.headers.get("X-Version")
        if wanted and update.get("version") != wanted:
            raise Refused("The update has a different version.")
        restart, answers = False, []
        for part in update["parts"]:
            if part["name"] == "system":
                other = install(self.rfile, part)
                restart = True
                answers.append("The new system is in slot %s. The panel restarts now." % other)
            elif part["name"] == "run" and os.path.exists(TEST):
                script = bytearray()
                copy(self.rfile, part["size"], part["sha256"], script.extend)
                path = LOGS + "/run.txt"
                with open(path, "wb") as out:
                    code = subprocess.run(["bash", "-s", log_part, running], input=bytes(script), stdout=out,
                                          stderr=subprocess.STDOUT, timeout=int(part.get("timeout", 300))).returncode
                with open(path, errors="replace") as out:
                    answers.append("%sscript ended with %d" % (out.read(), code))
            else:
                raise Refused("This panel does not accept the part %r." % part["name"])
        return restart, "\n".join(answers)

    def log_message(self, *arguments):
        pass


http.server.ThreadingHTTPServer(("", 8081), Handler).serve_forever()
