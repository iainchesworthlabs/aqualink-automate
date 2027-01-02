#!/usr/bin/python3
"""Keep the panel on the network, and serve its setup page to the browser of the panel itself.

Ethernet comes first. If it has no address for some seconds and a Wi-Fi network is set up, the panel uses Wi-Fi.
When Ethernet works again, Wi-Fi goes off. The settings are on the card, in settings.json.

usage: panel.py <log partition> <letter of the running system>
"""
import fcntl
import glob
import hashlib
import http.server
import json
import os
import re
import secrets
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

import authority
import connection
import fingers
import language
import pairing
import reporting
import slots
import theme
import tracing
import upgrade

FOLDER = os.path.dirname(os.path.abspath(__file__))
FONTS = FOLDER + "/web/vendor/fonts/"
PRIVATE = "/run/panel-private"  # The log page must not show the settings.
SETTINGS = PRIVATE + "/settings.json"
ROTATION = "/run/panel-rotation"
ZONE = "/run/panel-zone"
ZONES = "/usr/share/zoneinfo/zone.tab"
DEMO = "http://127.0.0.1:9004/index.html"
WIRED_WAIT = 12  # Seconds without a wired address before Wi-Fi starts.
WIRED_STABLE = 5  # Seconds with a wired address before Wi-Fi stops.
# The drivers for the Realtek chips that these frames can have, by the number of the chip. All others get r8723bs.
RTW88 = {"D723": ["rtw88_8723x", "rtw88_8723d", "rtw88_8723ds"], "D724": ["rtw88_8723x", "rtw88_8723d", "rtw88_8723ds"],
         "B703": ["rtw88_8723x", "rtw88_8703b", "rtw88_8723cs"], "C821": ["rtw88_8821c", "rtw88_8821cs"],
         "B822": ["rtw88_8822b", "rtw88_8822bs"], "C822": ["rtw88_8822c", "rtw88_8822cs"]}
log_part, running = sys.argv[1:3]
lock = threading.RLock()
checker = connection.Checker()


def note(text):
    print("%.0f s: %s" % (time.monotonic(), text), flush=True)


def run(*command, wait=20):
    try:
        # Only the name of the program: the other words can have the name of a network.
        with tracing.zone("run " + command[0]):
            return subprocess.run(command, capture_output=True, text=True, timeout=wait, errors="replace")
    except (OSError, subprocess.TimeoutExpired) as error:
        return subprocess.CompletedProcess(command, 1, "", str(error))


def read(path):
    try:
        with open(path) as file:
            return file.read().strip()
    except OSError:
        return ""


def on_card(command):
    """Run a command with the log partition mounted. The lock keeps the log writer away."""
    return run("flock", "/run/panel.lock", "sh", "-c",
               "mount -t vfat -o sync %s /mnt/log && { %s; result=$?; umount /mnt/log; exit $result; }" % (log_part, command)).returncode == 0


def load_settings():
    try:
        with open(SETTINGS) as file:
            found = json.load(file)
            return found if isinstance(found, dict) else {}
    except (OSError, ValueError):
        return {}


def save_settings():
    with open(SETTINGS + ".new", "w") as file:
        json.dump(settings, file)
    os.replace(SETTINGS + ".new", SETTINGS)
    # First a complete copy, then the change of the name, so that a power failure keeps the old settings.
    return on_card("cp %s /mnt/log/settings.new && sync && mv /mnt/log/settings.new /mnt/log/settings.json" % SETTINGS)


def keep(name, value):
    """Change one setting, and write to the card only if it is new."""
    with lock:
        before = settings.get(name, "")
        if before == value:
            return 200, {}
        settings[name] = value
        if not save_settings():
            settings[name] = before
            return 500, {"error": "error.not_saved"}
    return 200, {}


def adapters():
    """Return the names of the wired and the Wi-Fi adapter, or None."""
    wired = wifi = None
    for path in sorted(glob.glob("/sys/class/net/*")):
        name = os.path.basename(path)
        if os.path.exists(path + "/phy80211"):
            wifi = wifi or name
        elif os.path.exists(path + "/device"):
            wired = wired or name
    return wired, wifi


SIOCGIFADDR = 0x8915  # From linux/sockios.h.


def address(name):
    """Ask the kernel directly. The manager needs this each second, and to start the program `ip` costs much more."""
    if not name:
        return ""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as query:
        try:
            answer = fcntl.ioctl(query, SIOCGIFADDR, struct.pack("16s24x", name.encode()))
        except OSError:
            return ""
    found = socket.inet_ntoa(answer[20:24])
    return "" if found.startswith("169.254.") else found  # This is a local address without a router.


class Link:
    """The address of one adapter, from the router."""

    def __init__(self, metric):
        self.metric, self.name, self.process = metric, None, None

    def start(self, name):
        if self.process and self.name == name and self.process.poll() is None:
            return
        self.stop()
        self.name = name
        self.process = subprocess.Popen(["busybox", "udhcpc", "-f", "-i", name, "-s", FOLDER + "/dhcp.sh", "-t", "5", "-T", "2",
                                         "-A", "10", "-x", "hostname:aqualink-panel"], env=dict(os.environ, METRIC=str(self.metric)),
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        note("%s asks for an address" % name)

    def stop(self):
        if self.process:
            self.process.terminate()
            self.process.wait()
            run("ip", "addr", "flush", "dev", self.name)
            note("%s stops" % self.name)
        self.process = None


class Wifi:
    def __init__(self):
        self.link, self.process, self.tried = Link(600), None, False

    def adapter(self):
        """Load the driver only when somebody needs it."""
        name = adapters()[1]
        if name or self.tried:
            return name
        self.tried = True
        chips = [read(path) for path in glob.glob("/sys/bus/sdio/devices/*/modalias")]
        note("Wi-Fi chip: %s" % (", ".join(chips) or "none"))
        found = re.search(r"v024Cd([0-9A-F]{4})", " ".join(chips))
        modules = RTW88.get(found.group(1)) if found else None
        for module in ["libarc4"] + (["mac80211", "rtw88_core", "rtw88_sdio"] + modules if modules else ["r8723bs"]):
            path = "%s/modules/%s.ko" % (FOLDER, module)
            if os.path.exists(path):
                result = run("busybox", "insmod", path)
                if result.returncode:
                    note("%s: %s" % (module, result.stderr.strip()))
        for _ in range(20):
            name = adapters()[1]
            if name:
                self.keep_address(name)
                run("ip", "link", "set", name, "up")
                return name
            time.sleep(0.5)
        note("there is no Wi-Fi adapter")
        return None

    def keep_address(self, name):
        """Some chips have no hardware address, so the driver makes a new one at each start. Keep the first one for the router."""
        present = read("/sys/class/net/%s/address" % name)
        if not present or not int(present[:2], 16) & 2:
            return
        if not settings.get("wifi_hardware"):
            settings["wifi_hardware"] = present
            save_settings()
        run("ip", "link", "set", name, "address", settings["wifi_hardware"])

    def start(self):
        name = self.adapter()
        if not name:
            return
        if not self.process or self.process.poll() is not None:
            saved = settings["wifi"]
            key = "psk=%s\n key_mgmt=WPA-PSK WPA-PSK-SHA256" % saved["psk"] if saved.get("psk") else "key_mgmt=NONE"
            with open(PRIVATE + "/wifi.conf", "w") as file:
                file.write("ctrl_interface=%s/wpa\ncountry=%s\nnetwork={\n ssid=%s\n scan_ssid=1\n %s\n}\n"
                           % (PRIVATE, country(), saved["ssid"].encode().hex(), key))
            self.process = subprocess.Popen(["wpa_supplicant", "-i", name, "-D", "nl80211", "-c", PRIVATE + "/wifi.conf"],
                                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            note("Wi-Fi starts")
        if self.state() == "COMPLETED":
            self.link.start(name)

    def state(self):
        name = adapters()[1]
        if not name or not self.process or self.process.poll() is not None:
            return "OFF"
        found = re.search(r"^wpa_state=(.*)$", run("wpa_cli", "-p", PRIVATE + "/wpa", "-i", name, "status", wait=5).stdout, re.M)
        return found.group(1) if found else "STARTING"

    def stop(self):
        self.link.stop()
        if self.process:
            self.process.terminate()
            self.process.wait()
            note("Wi-Fi stops")
        self.process = None

    def scan(self):
        name = self.adapter()
        if not name:
            return None
        found = {}
        for _ in range(3):
            result = run("iw", "dev", name, "scan", wait=25)
            for block in re.split(r"^BSS ", result.stdout, flags=re.M)[1:]:
                ssid = re.search(r"^\s*SSID: (.+)$", block, re.M)
                strength = re.search(r"signal: (-?[0-9.]+)", block)
                if not ssid or "\\x00" in ssid.group(1):
                    continue
                # iw writes bytes that are not plain text as \xNN.
                text = re.sub(rb"\\x([0-9a-f]{2})", lambda m: bytes.fromhex(m.group(1).decode()), ssid.group(1).encode()).decode("utf-8", "replace")
                level = float(strength.group(1)) if strength else -100.0
                locked = "RSN:" in block or "WPA:" in block or "Privacy" in block
                # The chip knows WPA2 with a password. It does not know networks with only WPA3 or with a user name.
                usable = not locked or bool(re.search(r"Authentication suites:.*\bPSK\b", block))
                if text not in found or found[text]["level"] < level:
                    found[text] = {"ssid": text, "level": level, "locked": locked, "usable": usable}
            if found:
                break
            time.sleep(2)
        return sorted(found.values(), key=lambda item: -item["level"])


wired_link, wifi = Link(100), Wifi()
state = {}


def step(since):
    """One turn of the manager. `since` holds the times when Ethernet last had, and last did not have, an address."""
    wired, _ = adapters()
    now = time.monotonic()
    cable = False
    if wired:
        if read("/sys/class/net/%s/operstate" % wired) == "down" and not int(read("/sys/class/net/%s/flags" % wired) or "0", 16) & 1:
            run("ip", "link", "set", wired, "up")
        cable = read("/sys/class/net/%s/carrier" % wired) == "1"
    if cable:
        wired_link.start(wired)
    else:
        wired_link.stop()
    wired_address = address(wired) if cable else ""
    since["with" if wired_address else "without"] = now
    if settings.get("wifi"):
        if not wired_address and now - since["with"] > WIRED_WAIT:
            wifi.start()
        elif wired_address and now - since["without"] > WIRED_STABLE and (wifi.process or wifi.link.process):
            wifi.stop()
    elif wifi.process:
        wifi.stop()
    wireless = adapters()[1]
    new = {"wired": {"present": bool(wired), "cable": cable, "address": wired_address},
           "wifi": {"network": settings.get("wifi", {}).get("ssid", ""), "state": wifi.state() if wifi.process else "OFF",
                    "address": address(wireless) if wifi.process else ""}}
    if new != {key: state.get(key) for key in new}:
        # Everybody in the home network can read the log page, so leave the name of the Wi-Fi network out.
        note(json.dumps(dict(new, wifi=dict(new["wifi"], network=bool(new["wifi"]["network"])))))
    state.update(new)


def manage():
    tracing.thread("network")
    begin = time.monotonic()
    since = {"with": begin, "without": begin}
    while True:
        try:
            with lock, tracing.zone("look at the network"):
                step(since)
        except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
            note("fault: %r" % error)
        time.sleep(1)


def clock():
    """Set the time. The panel has no battery for its clock."""
    while True:
        done = False
        try:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as query:
                query.settimeout(5)
                query.sendto(b"\x23" + 47 * b"\0", ("2.debian.pool.ntp.org", 123))
                answer = query.recv(48)
            seconds, fraction = struct.unpack("!II", answer[40:48])
            if len(answer) == 48 and answer[0] & 7 == 4 and 0 < answer[1] < 16 and seconds:
                right = seconds - 2208988800 + fraction / 2 ** 32
                if abs(right - time.time()) > 0.5:
                    note("the clock was wrong by %.1f s" % (right - time.time()))
                    time.clock_settime(time.CLOCK_REALTIME, right)
                done = True
        except (OSError, struct.error, IndexError):
            pass
        time.sleep(3600 if done else 15)


def screen():
    """Return the brightness in percent, the minutes without a touch before the screen becomes dark (0 is never),
    and the locked position of the picture in degrees (0 is horizontal)."""
    saved = settings.get("screen", {})
    return {"brightness": saved.get("brightness", 80), "minutes": saved.get("minutes", 10), "rotation": saved.get("rotation", 0)}


def tell_rotation():
    """touchmap.py reads the position from this file, because it must turn the touches too."""
    with open(ROTATION + ".new", "w") as file:
        file.write(str(screen()["rotation"]))
    os.replace(ROTATION + ".new", ROTATION)


def zones():
    """Return the time zones and the country of each one."""
    with open(ZONES, encoding="utf-8") as file:
        rows = [line.split("\t") for line in file if not line.startswith("#")]
    return {row[2].strip(): row[0] for row in rows}


def country():
    """The country decides the permitted Wi-Fi channels. 00 permits only the channels that all countries have."""
    return zones().get(settings.get("zone"), "00")


def tell_zone():
    with open(ZONE + ".new", "w") as file:
        file.write(settings.get("zone", "Etc/UTC"))
    os.replace(ZONE + ".new", ZONE)


def is_new():
    """The guided first start is not finished. Settings from before that guide have an address, but no "ready"."""
    return not settings.get("ready", "address" in settings)


def restart_browser():
    """The browser reads the time zone and the first screen only when it starts. /opt/panel/start starts it again."""
    subprocess.Popen(["sh", "-c", "sleep 1; pkill -x cage"])


def restart():
    subprocess.Popen(["sh", "-c", "sleep 1; sync; exec /opt/panel/restart"])


def forget_authority():
    """An accepted certificate is only for one server."""
    if not authority.current(settings) and settings.pop("authority", None):
        authority.tell_browser(None)


def wants_tests():
    """Offer test versions if the person selected that, or if nobody decided and this is a test version."""
    return settings.get("test_versions", upgrade.is_test(upgrader.present))


def looks_daily():
    return settings.get("look_daily", True)


def previous(fresh=False):
    """Return the version of the other system on the card. While an installation writes there, there is no such system."""
    if upgrader.phase != "idle":
        card.clear()
        return ""
    if fresh or "previous" not in card:
        card["previous"] = slots.version(slots.other(running))
    return card["previous"]


def returned():
    """Say if the other system did not start correctly, so that the panel went back to this one (see `start`)."""
    found = re.match(r"The system ([ab]) did not start", read("/run/panel/last-update.txt"))
    return bool(found) and found.group(1) != running


card = {}
upgrader = upgrade.Upgrade(read(FOLDER + "/version"), wants_tests, looks_daily, note)


def panel_number():
    """Return the number that tells panels apart in Aqualink Automate. It is random, and not the address of the hardware."""
    with lock:
        if not re.fullmatch("[0-9a-f]{32}", str(settings.get("number"))):
            settings["number"] = secrets.token_hex(16)
            save_settings()
        return settings["number"]


def report_target():
    """Return where the reports go: the address, the key of the panel, and the accepted authority."""
    target = app_address()
    if target == DEMO or not app_answers()["ok"]:
        return None
    with lock:
        return app_address(), pairing.current(settings).get("key"), authority.current(settings)


def shown(certificate):
    return certificate and {key: value for key, value in certificate.items() if key != "pem"}


def app_address():
    return settings.get("address") or DEMO


def app_answers():
    """Say if the pool app answers, and why not."""
    target = app_address()
    if target == DEMO:
        return {"ok": True, "text": ""}  # The example data is on the panel itself.
    found = checker.ask(target, authority.current(settings))
    # A proxy can send http to https. Keep that address, because the key of the panel is only for one address.
    final = found.get("final", target)
    if found["ok"] and final != target:
        with lock:
            if settings.get("address") == target:
                note("the server uses a different address, so the panel uses it too")
                pairing.set_address(settings, final)
                forget_authority()
                save_settings()
    return found


class Page(http.server.BaseHTTPRequestHandler):
    timeout = 60

    def parse_request(self):
        good = super().parse_request()
        if good:
            tracing.thread("request")
            tracing.say("%s %s" % (self.command, self.path.split("?")[0]))
        return good

    def send(self, status, body, kind="application/json"):
        body = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/state":
            with tracing.zone("ask the app"):
                found = app_answers()
            answer = dict(state, address=settings.get("address", ""), page=app_address(), answers=found["ok"], problem=found["text"],
                          offered=shown(found.get("offered")), accepted=settings.get("authority", {}).get("name", ""),
                          version=read(FOLDER + "/version"), screen=screen(),
                          zone=settings.get("zone", ""), language=language.current(settings), theme=theme.current(settings), new=is_new(), start=settings.get("start", "simple"), tracy=bool(tracing.tracy), offer=upgrader.state()["offer"])
            return self.send(200, answer)
        if self.path == "/screen":
            return self.send(200, screen())
        if self.path == "/upgrade":
            return self.send(200, dict(upgrader.state(), previous=previous(), returned=returned(), tests=wants_tests(), daily=looks_daily(),
                                             address=state.get("wired", {}).get("address") or state.get("wifi", {}).get("address", "")))
        # Another web page cannot send this header, so it cannot read the key.
        if self.path == "/pairing" and self.headers.get("X-Panel") == "1":
            with lock:
                return self.send(200, pairing.current(settings))
        if self.path == "/zones":
            return self.send(200, {"zones": sorted(zones())})
        if self.path in ("/languages/%s.json" % code for code in language.known()):
            with open(FOLDER + self.path, "rb") as file:
                return self.send(200, file.read())
        # The fonts of the web interface.
        name = self.path.rpartition("/")[2]
        if self.path == "/fonts/" + name and re.fullmatch(r"[\w-]+\.(css|woff2)", name) and os.path.exists(FONTS + name):
            with open(FONTS + name, "rb") as file:
                return self.send(200, file.read(), "text/css; charset=utf-8" if name.endswith(".css") else "font/woff2")
        if self.path.split("?")[0] == "/":
            with open(FOLDER + "/panel.html", "rb") as file:
                return self.send(200, file.read(), "text/html; charset=utf-8")
        self.send(404, {})

    def do_POST(self):
        # Another web page cannot send this header without a permission that this service never gives.
        if self.headers.get("X-Panel") != "1":
            return self.send(403, {"error": "error.setup_only"})
        try:
            size = int(self.headers.get("Content-Length", 0))
            data = json.loads(self.rfile.read(size) or b"{}") if 0 <= size <= 4096 else None
            if not isinstance(data, dict):
                raise ValueError
        except ValueError:
            return self.send(400, {"error": "error.request"})
        action = {"/scan": self.scan, "/wifi": self.wifi, "/address": self.address, "/screen": self.screen, "/zone": self.zone,
                  "/language": self.language, "/theme": self.theme, "/tracy": self.tracy,
                  "/pairing": self.pairing, "/trust": self.trust,
                  "/upgrade/look": self.look, "/upgrade/install": self.install, "/upgrade/return": self.go_back, "/upgrade/tests": self.tests, "/upgrade/daily": self.daily,
                  "/calibrate": self.calibrate, "/touches": self.touches, "/finish": self.end_guide, "/guide": self.start_guide}.get(self.path)
        if not action:
            return self.send(404, {})
        with tracing.zone(self.path):
            answer = action(data)
        self.send(*answer)

    def scan(self, _):
        with lock:
            found = wifi.scan()
        if found is None:
            return 503, {"error": "error.wifi_adapter"}
        return 200, {"networks": found}

    def wifi(self, data):
        ssid, password = data.get("ssid"), data.get("password", "")
        with lock:
            if ssid is None:
                settings.pop("wifi", None)
            else:
                if not isinstance(ssid, str) or not 0 < len(ssid.encode()) <= 32 or not isinstance(password, str):
                    return 400, {"error": "error.network_name"}
                saved = {"ssid": ssid}
                if password:
                    if not 8 <= len(password.encode()) <= 63:
                        return 400, {"error": "error.password"}
                    saved["psk"] = hashlib.pbkdf2_hmac("sha1", password.encode(), ssid.encode(), 4096, 32).hex()
                settings["wifi"] = saved
            wifi.stop()
            return (200, {}) if save_settings() else (500, {"error": "error.not_saved"})

    def address(self, data):
        text = data.get("address")
        if not isinstance(text, str):
            return 400, {"error": "error.address"}
        text = text.strip()
        if text and "://" not in text:
            text = "http://" + text
        try:
            parts = urllib.parse.urlsplit(text)
            good = not text or (parts.scheme in ("http", "https") and bool(parts.hostname) and (parts.port or 1) > 0)
        except ValueError:
            good = False
        if not good or re.search(r"[\s\"'<>\\]", text):
            return 400, {"error": "error.address"}
        with lock:
            settings["ready"] = not is_new()
            pairing.set_address(settings, text)
            forget_authority()
            return (200, {"page": app_address()}) if save_settings() else (500, {"error": "error.not_saved"})

    def pairing(self, data):
        """Keep the key that the page got from Aqualink Automate, or remove it."""
        key = data.get("key")
        if not isinstance(data.get("page"), str) or not (key is None or pairing.valid(key)):
            return 400, {"error": "error.key"}
        with lock:
            before = settings.get("pairing")
            allowed, changed = pairing.change(settings, data["page"], key)
            if not allowed:
                return 403, {"error": "error.other_page"}
            if changed and not save_settings():
                # The browser sends the key again when the page loads.
                settings.pop("pairing", None)
                if before:
                    settings["pairing"] = before
                return 500, {"error": "error.not_saved"}
        return 200, {}

    def trust(self, data):
        """Accept the authority that the person compared, or remove it. The fingerprint must be the one on the screen."""
        wanted = data.get("fingerprint")
        with lock:
            address, offered = app_address(), app_answers().get("offered")
            before = settings.pop("authority", None)
            if wanted is not None:
                if not offered or offered["fingerprint"] != wanted:
                    if before:
                        settings["authority"] = before
                    return 409, {"error": "error.certificate_changed"}
                settings["authority"] = {"origin": pairing.origin(address), "pem": offered["pem"], "name": offered["name"]}
            saved = save_settings()
            if not saved:
                settings.pop("authority", None)
                if before:
                    settings["authority"] = before
            authority.tell_browser(authority.current(settings))
        if not is_new():
            restart_browser()
        return (200, {}) if saved else (500, {"error": "error.not_saved"})

    def screen(self, data):
        new = dict(screen(), **{key: data[key] for key in ("brightness", "minutes", "rotation") if key in data})
        if new["brightness"] not in range(20, 101) or new["minutes"] not in (0, 2, 5, 10, 30, 60) \
                or new["rotation"] not in (0, 90, 180, 270):
            return 400, {"error": "error.value"}
        with lock:
            settings["screen"] = new
            tell_rotation()
            return (200, new) if save_settings() else (500, {"error": "error.not_saved"})

    def zone(self, data):
        if data.get("zone") not in zones():
            return 400, {"error": "error.zone"}
        with lock:
            settings["zone"] = data["zone"]
            tell_zone()
            # Wi-Fi starts again with the channels of the country.
            wifi.stop()
            saved = save_settings()
        if not is_new():
            restart_browser()
        return (200, {}) if saved else (500, {"error": "error.not_saved"})

    def language(self, data):
        code = data.get("language")
        return keep("language", code) if code in language.known() else (400, {"error": "error.language"})

    def theme(self, data):
        name = data.get("theme")
        return keep("theme", name) if name in theme.KNOWN else (400, {"error": "error.request"})

    def tracy(self, data):
        """Tracy starts and stops only with the programs that it records, so the panel starts again."""
        if not isinstance(data.get("on"), bool):
            return 400, {"error": "error.request"}
        status, answer = keep("tracy", data["on"])
        if status == 200 and data["on"] != bool(tracing.tracy):
            restart()
        return status, answer

    def look(self, data):
        upgrader.look(now=data.get("now") is True)
        return 200, {}

    def install(self, data):
        return (200, {}) if upgrader.install(data.get("version")) else (409, {"error": "upgrade.changed"})

    def tests(self, data):
        if not isinstance(data.get("on"), bool):
            return 400, {"error": "error.request"}
        if upgrader.phase != "idle":
            return 409, {"error": "upgrade.changed"}
        answer = keep("test_versions", data["on"])
        upgrader.forget()
        return answer

    def daily(self, data):
        """Say if the panel can ask GitHub by itself. A person can always look for a new version."""
        return keep("look_daily", data["on"]) if isinstance(data.get("on"), bool) else (400, {"error": "error.request"})

    def go_back(self, data):
        """Start the other system on the card, as a trial. If it does not start correctly, this one comes back."""
        found = previous(fresh=True)  # An installation from a computer can also change it.
        if not found or data.get("version") != found:
            return 409, {"error": "upgrade.changed"}
        if not on_card("echo '%s 0' > /mnt/log/trial.txt" % slots.other(running)):
            return 500, {"error": "error.card"}
        restart()
        return 200, {}

    def end_guide(self, data):
        """End the guided first start."""
        if data.get("start") not in ("simple", "dashboard"):
            return 400, {"error": "error.first_screen"}
        with lock:
            settings.setdefault("address", "")
            settings.update(start=data["start"], ready=True)
            saved = save_settings()
        restart_browser()
        return (200, {}) if saved else (500, {"error": "error.not_saved"})

    def start_guide(self, _):
        """Show the guided first start again. The settings stay, so each step shows the present value."""
        with lock:
            settings["ready"] = False
            return (200, {}) if save_settings() else (500, {"error": "error.not_saved"})

    def touches(self, data):
        return 200, {"touches": fingers.watch(data.get("new") is True)}

    def calibrate(self, _):
        if not on_card("[ ! -e /mnt/log/touch-matrix.txt ] || mv /mnt/log/touch-matrix.txt /mnt/log/touch-matrix.old"):
            return 500, {"error": "error.card"}
        restart()
        return 200, {}

    def log_message(self, *arguments):
        pass


tracing.start("settings service")
os.makedirs(PRIVATE, mode=0o700, exist_ok=True)
on_card("cp /mnt/log/settings.json %s 2>/dev/null" % SETTINGS)
settings = load_settings()
tell_rotation()
tell_zone()
authority.tell_browser(authority.current(settings))
signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
threading.Thread(target=manage, daemon=True).start()
threading.Thread(target=clock, daemon=True).start()
threading.Thread(target=upgrader.watch, daemon=True).start()
threading.Thread(target=reporting.Reporter(panel_number(), upgrader, returned, report_target).run, daemon=True).start()
tracing.Server(("127.0.0.1", 9005), Page).serve_forever()
