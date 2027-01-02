"""Tell Aqualink Automate the version of this panel, and install its version when a person asks for that there.

The application never connects to the panel. It puts the request into the answer to a report. The panel gets the file from
GitHub itself (see upgrade.py), and refuses a version that is not newer and a file without the signature."""
import http.client
import json
import re
import time
import urllib.parse
import urllib.request

import authority

OFTEN, SELDOM, MISSING = 3, 30, 300  # Seconds: during an upgrade, usually, and if the application does not have this route.


class NoRedirect(urllib.request.HTTPRedirectHandler):
    """The key of the panel is only for the address in the settings."""

    def redirect_request(self, *_):
        return None


def send(address, body, key=None, pem=None):
    """Send one report and return the answer."""
    # The application can require X-Requested-With, which another web page cannot send.
    headers = {"Content-Type": "application/json", "X-Requested-With": "aqualink-panel"}
    if key:
        headers["Authorization"] = "Bearer " + key
    request = urllib.request.Request(urllib.parse.urljoin(address, "api/wall-panels/report"), json.dumps(body).encode(), headers)
    opener = urllib.request.build_opener(NoRedirect, urllib.request.HTTPSHandler(context=authority.context(pem)))
    with opener.open(request, timeout=10) as answer:
        return json.loads(answer.read(4096))


class Reporter:
    def __init__(self, number, upgrader, returned, target, send=send):
        """`number` tells the application which panel this is. `returned` says if the panel went back to this version.
        `target` gives the address, the key and the accepted authority, or None without an application."""
        self.number, self.upgrader, self.returned, self.target, self.send = number, upgrader, returned, target, send
        self.handled = ""

    def report(self):
        state = self.upgrader.state()
        problem = state["problem"] or ("upgrade.returned" if state["phase"] == "idle" and self.returned() else "")
        return {"id": self.number, "version": state["present"], "phase": state["phase"], "percent": state["percent"],
                "problem": problem.removeprefix("upgrade."), "handled": self.handled}

    def turn(self):
        """Send one report, and do what the application asks. Return the seconds before the next report."""
        target = self.target()
        if not target:
            return SELDOM
        try:
            answer = self.send(target[0], self.report(), *target[1:])
        except urllib.error.HTTPError as error:
            return MISSING if error.code in (404, 405) else SELDOM  # An application from before this route.
        except (OSError, ValueError, http.client.HTTPException):
            return SELDOM
        wanted = answer.get("upgrade") if isinstance(answer, dict) else None
        if isinstance(wanted, dict) and re.fullmatch(r"\d{1,20}", str(wanted.get("request"))) and wanted["request"] != self.handled:
            self.handled = wanted["request"]
            self.upgrader.install_from_release(str(wanted.get("version")))
            return OFTEN
        return SELDOM if self.upgrader.phase == "idle" else OFTEN

    def run(self):
        while True:
            time.sleep(self.turn())
