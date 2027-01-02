"""Find a new version of the panel system on GitHub, and install it. Only a person starts an installation.

update.py does the installation itself, as for a file from a computer: it checks the signature and the checksum, and
writes to the system that is not in use. This module only finds the file and passes it on."""
import http.client
import json
import re
import threading
import time
import urllib.error
import urllib.request

import slots

PROJECT = "iainchesworthlabs/aqualink-automate"
RELEASES = "https://api.github.com/repos/%s/releases?per_page=30" % PROJECT
RELEASE = "https://api.github.com/repos/%s/releases/tags/v" % PROJECT
FILES = "https://github.com/%s/releases/download/" % PROJECT
NAME = "aqualink-automate-panel-p156w-%s.upd"
INSTALLER = ("127.0.0.1", 8081)
DAY = 24 * 3600
TRIES = 6  # A Wi-Fi connection can stop for some seconds. Then continue with the rest of the file.
PAUSE = 5
FRESH = 600  # Seconds before the page asks GitHub again by itself.


def order(version):
    """Return a value that sorts versions, such as 0.18.0-beta.5, 0.18.0-rc.10, 0.18.0. None is not a version."""
    found = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)(?:-([a-z]+)\.(\d+))?", version)
    if not found:
        return None
    main, kind, number = tuple(map(int, found.groups()[:3])), found.group(4), found.group(5)
    return main + ((0, kind, int(number)) if kind else (1, "", 0),)


def is_test(version):
    """A version that is for tests has a name such as 0.18.0-rc.10."""
    return "-" in version


def newest(releases, present, tests):
    """Return the newest release with a file for this panel, if it is newer than the present version."""
    best = None
    for release in releases:
        version = str(release.get("tag_name", "")).removeprefix("v")
        place = order(version)
        if place is None or release.get("draft") or (is_test(version) and not tests):
            continue
        for file in release.get("assets", ()):
            address = str(file.get("browser_download_url", ""))
            if file.get("name") == NAME % version and address.startswith(FILES) and (best is None or place > order(best["version"])):
                best = {"version": version, "address": address, "size": int(file["size"])}
    here = order(present)
    return best if best and (here is None or order(best["version"]) > here) else None


def fetch(address, start=0):
    headers = {"User-Agent": "aqualink-panel"}
    if start:
        headers["Range"] = "bytes=%d-" % start
    return urllib.request.urlopen(urllib.request.Request(address, headers=headers), timeout=30)


class Download:
    """A file from the network. If the connection stops, it continues where it was."""

    def __init__(self, address, size, tell, get=fetch, sleep=time.sleep):
        self.address, self.size, self.tell, self.get, self.sleep = address, size, tell, get, sleep
        self.done, self.answer, self.failed = 0, None, 0

    def read(self, count):
        while self.done < self.size:
            try:
                if not self.answer:
                    self.answer = self.get(self.address, self.done)
                    if self.done and self.answer.status != 206:
                        raise slots.Refused("The server cannot continue the file.")
                block = self.answer.read(min(count, self.size - self.done))
                if not block:
                    raise OSError("The connection stopped.")
            except (OSError, http.client.HTTPException):
                self.answer, self.failed = None, self.failed + 1
                if self.failed >= TRIES:
                    raise
                self.sleep(PAUSE)
                continue
            self.failed = 0
            self.done += len(block)
            self.tell(self.done)
            return block
        return b""


class Upgrade:
    def __init__(self, present, tests, daily, note):
        """`tests` tells if the person also wants test versions, and `daily` if the panel can look by itself. `note` writes a
        line to the log."""
        self.present, self.tests, self.daily, self.note = present, tests, daily, note
        self.lock = threading.Lock()
        self.phase, self.percent, self.problem, self.offer, self.looked = "idle", 0, "", None, None

    def state(self):
        offer = self.offer
        return {"present": self.present, "phase": self.phase, "percent": self.percent, "problem": self.problem,
                "looked": self.looked is not None, "offer": offer["version"] if offer else ""}

    def start(self, phase, work):
        """Do one thing at a time, and not in the program that answers the page."""
        with self.lock:
            if self.phase != "idle":
                return False
            self.phase, self.percent, self.problem = phase, 0, ""

        def run():
            try:
                work()
            except Exception as error:  # Each fault must be visible on the page, and the next try must be possible.
                self.note("upgrade: %r" % error)
                self.problem = self.problem or ("upgrade.no_answer" if self.phase == "looking" else "upgrade.failed")
                self.phase = "idle"
        threading.Thread(target=run, daemon=True).start()
        return True

    def look(self, now=True):
        """Ask GitHub for the newest version. Without `now`, only if the panel can look by itself and the last answer is old."""
        if not now and (not self.daily() or self.looked is not None and time.monotonic() - self.looked < FRESH):
            return False

        def work():
            with fetch(RELEASES) as answer:
                found = newest(json.load(answer), self.present, self.tests())
            self.offer, self.looked, self.phase = found, time.monotonic(), "idle"
        return self.start("looking", work)

    def forget(self):
        """The person wants different versions now, so the last answer does not count."""
        self.offer = self.looked = None

    def install(self, version):
        """Install the version that the person saw on the page."""
        offer = self.offer
        if not offer or offer["version"] != version:
            return False
        return self.start("loading", lambda: self.get(offer))

    def install_from_release(self, version):
        """Install this version, which a person selected in Aqualink Automate."""
        def work():
            if not order(version):
                found = None
            else:
                try:
                    with fetch(RELEASE + version) as answer:
                        found = newest([json.load(answer)], self.present, True)
                except urllib.error.HTTPError as error:
                    if error.code != 404:
                        raise
                    found = None
            if not found:
                self.problem = "upgrade.changed"
                raise slots.Refused("version %s is not a newer release for this panel" % version)
            self.offer, self.phase = found, "loading"
            self.get(found)
        return self.start("looking", work)

    def get(self, offer):
        """Pass the file to the installer."""
        version = offer["version"]

        def tell(done):
            self.percent = done * 100 // offer["size"]
            if done == offer["size"]:
                self.phase = "checking"  # update.py reads the system from the card again.

        self.note("upgrade to %s" % version)
        source = Download(offer["address"], offer["size"], tell)
        connection = http.client.HTTPConnection(*INSTALLER, timeout=1200)
        connection.putrequest("PUT", "/")
        connection.putheader("Content-Length", str(offer["size"]))
        connection.putheader("X-Version", version)
        connection.endheaders()
        try:
            while block := source.read(1 << 18):
                connection.send(block)
        except (BrokenPipeError, ConnectionResetError):
            pass  # The installer refused the file. Its answer has the reason.
        answer = connection.getresponse()
        text = answer.read().decode(errors="replace").strip()
        self.note("upgrade: %s" % text)
        if answer.status != 200:
            raise slots.Refused(text)
        self.phase = "restarting"

    def watch(self):
        """Look once each day, so that the setup page can show that there is a new version."""
        time.sleep(300)
        while True:
            self.look(now=False)
            time.sleep(DAY)
