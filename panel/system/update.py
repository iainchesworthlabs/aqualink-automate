#!/usr/bin/python3
"""Take a signed update for this panel over the home network, on port 8081.

An update file has a short header, a list of its parts (JSON), an Ed25519 signature of that list, and
then the parts. Nothing is used before the signature and the checksum of a part are correct:

  system  a new system image. It goes to the system partition that is not in use, and the panel starts it
          as a trial. If it does not start correctly two times, the old system comes back.
  run     a shell script for a test. Its output is the answer. Only a test system accepts this part.

usage: update.py <log partition> <letter of the running system>
"""
import fcntl
import glob
import hashlib
import http.server
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading

MAGIC = b"AQPANEL1"
KEY = "/opt/panel/update.pub"
TEST = "/opt/panel/test"
LOGS = "/run/panel"
CHUNK = 1 << 20
SETRO = 0x125D  # BLKROSET
log_part, running = sys.argv[1:3]
busy = threading.Lock()


class Refused(Exception):
    pass


def partition(name):
    """Return the partition of the SD card with this name. Never the internal storage."""
    for path in glob.glob("/sys/class/block/mmcblk*p*"):
        with open(path + "/uevent") as file:
            found = "PARTNAME=%s\n" % name in file.read()
        kind = os.path.join(os.path.dirname(os.path.realpath(path)), "device/type")
        if found and os.path.exists(kind) and open(kind).read().strip() == "SD":
            return "/dev/" + os.path.basename(path)
    raise Refused("There is no partition %s on the card." % name)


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


def copy(source, size, digest, write):
    """Pass one part of the update to write() and check it."""
    seen, left = hashlib.sha256(), size
    while left:
        block = source.read(min(CHUNK, left))
        if not block:
            raise Refused("The update file is too short.")
        seen.update(block)
        write(block)
        left -= len(block)
    if seen.hexdigest() != digest:
        raise Refused("A part of the update has a wrong checksum.")


def install(source, part):
    other = "b" if running == "a" else "a"
    device = partition("system-" + other)
    with open("/sys/class/block/%s/size" % os.path.basename(device)) as file:
        if part["size"] > int(file.read()) * 512:
            raise Refused("The new system is too large.")
    # From here the other system is not complete, so a trial of it must not start.
    on_card("rm -f /mnt/log/trial.txt")
    handle = os.open(device, os.O_RDWR)
    try:
        fcntl.ioctl(handle, SETRO, struct.pack("i", 0))
    finally:
        os.close(handle)
    with open(device, "r+b", buffering=0) as disk:
        copy(source, part["size"], part["sha256"], disk.write)
        os.fsync(disk.fileno())
        os.posix_fadvise(disk.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
        disk.seek(0)
        copy(disk, part["size"], part["sha256"], lambda block: None)
    on_card("echo '%s 0' > /mnt/log/trial.txt" % other)
    return other


def on_card(command):
    """Run a command with the log partition mounted. The lock keeps the log writer away."""
    subprocess.run(["flock", LOGS + ".lock", "sh", "-c",
                    "mount -t vfat -o sync %s /mnt/log && { %s; umount /mnt/log; }" % (log_part, command)], check=True)


class Handler(http.server.BaseHTTPRequestHandler):
    timeout = 60

    def answer(self, status, text):
        body = (text.rstrip("\n") + "\n").encode()
        self.send_response(status)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        with open("/opt/panel/version") as file:
            self.answer(200, "Panel system %s, in slot %s. Send a signed update here with PUT." % (file.read().strip(), running))

    def do_PUT(self):
        if not busy.acquire(blocking=False):
            return self.answer(409, "Another update is in progress.")
        try:
            restart, text = self.update()
            self.answer(200, text)
        except (Refused, OSError, ValueError, KeyError, struct.error, subprocess.SubprocessError) as error:
            restart, text = False, "REFUSED: %s" % error
            self.answer(400, text)
        finally:
            busy.release()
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
        restart, answers = False, []
        for part in json.loads(text)["parts"]:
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
