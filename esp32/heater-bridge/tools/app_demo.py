#!/usr/bin/env python3
"""Runs the heater bridge and the real Aqualink Automate app on one simulated link, and compares them.

    python3 app_demo.py --simulate <heater_bridge_simulator> --app <aqualink-automate>

    python3 app_demo.py --replay <log of bench.py --log> --app <aqualink-automate> [--speed 10]

The second form plays the bytes of an earlier run, such as one with the AquaLink emulator, into the app.

The app only listens, as it does on a link that another heater serves. A recording gives it the equipment of a
panel. After that, a small panel in this file asks the bridge for heat, and the app hears both sides.
The three parts of the checks run at the same time, each with its own app and bridge, in less than a minute.
Everything is simulated and runs on this computer. It proves no times: TCP does not have the timing of RS-485.
"""

import argparse
import json
import queue
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path

from bench import COMMAND, Bench, SimulatedBoard, make_handler
from board_check import Board, check, count_failed

ROOT = Path(__file__).resolve().parents[3]
RECORDING = ROOT / "test" / "fixtures" / "onetouch_equipment_toggle.cap"
PARTS = ("heating", "faults", "link")
ALERT_PARTS = {"alert-refrigerant": "refrigerant", "alert-no-start": "no_start", "alert-no-data": "no_data", "alert-silent": "refrigerant"}
POLL_PERIOD_S = 0.25
JXI = 0x68


def frame(destination, content):
    body = bytes([destination, *content])
    body += bytes([(0x10 + 0x02 + sum(body)) & 0xFF])
    return b"\x10\x02" + body.replace(b"\x10", b"\x10\x00") + b"\x10\x03"


def frames_of(recording):
    """The messages that the app received in a recording. Messages to a JXi are left out: this file sends them."""
    data = bytearray()
    for line in recording.read_text(encoding="utf-8").splitlines():
        if not line.startswith("#") and "] W" not in line:
            data += bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]{2})\b", line))
    for part in re.findall(rb"\x10\x02.*?\x10\x03", bytes(data), re.DOTALL):
        if part[2] & 0xFC != JXI:
            yield part


class HeaterReports:
    """Reads what the JXi tells the panel: for each body of water, if it heats and how many faults it has."""

    def __init__(self):
        self.buffer = b""
        self.asked = None

    def push(self, data):
        self.buffer += data
        while match := re.search(rb"\x10\x02(.*?)\x10\x03", self.buffer, re.DOTALL):
            self.buffer = self.buffer[match.end():]
            body = match[1].replace(b"\x10\x00", b"\x10")
            if (0x12 + sum(body[:-1])) & 0xFF != body[-1]:
                self.asked = None
            elif body[0] == JXI and body[1] == 0x0C:
                self.asked = body[2]
            elif body[0] == 0x00 and body[1] == 0x0D and self.asked is not None:
                faults = bool(body[2] & 0x10) + body[4].bit_count()
                heats = bool(body[2] & 0x08)
                yield {label: (heats and bool(self.asked & bit), faults) for label, bit in (("Pool Heat", 0x01), ("Spa Heat", 0x02))}
                self.asked = None


def start_app(program, serial_port, app_port, folder):
    """Starts the app. It listens on the given port, and cannot send."""
    with (Path(folder) / "app.log").open("w") as log_file:
        return subprocess.Popen(
            [str(Path(program).resolve()), "--remote-serial-port", f"127.0.0.1:{serial_port}", "--rawtcp",
             "--jandy-disable-emulation", "--disable-https", "--address", "127.0.0.1", "--http-port", str(app_port),
             "--settings-file", f"{folder}/settings.conf", "--schedules-file", f"{folder}/schedules.json"],
            cwd=folder, stdout=log_file, stderr=subprocess.STDOUT)


class Link:
    """One pair of wires: each byte of the panel and of the bridge goes to the app too."""

    def __init__(self, app_socket):
        self.app = app_socket
        self.from_panel = queue.Queue()
        self.lock = threading.Lock()
        self.damage_replies = False
        self.replies = 0

    def to_app(self, data):
        with self.lock:
            self.app.sendall(data)

    # The functions that bench.py uses of a serial port.
    in_waiting = 0

    def read(self, _size):
        return self.from_panel.get()

    def write(self, data):
        self.replies += 1
        if self.damage_replies:
            data = data[:4] + bytes([data[4] ^ 0xFF]) + data[5:]
        self.to_app(data)


class Panel:
    """Asks the bridge for heat four times a second. The steps below change what it asks."""

    def __init__(self, link):
        self.link = link
        self.spa = False
        self.heat = False
        self.fahrenheit = False
        self.water = 20
        self.spa_set_point = 39
        self.pool_set_point = 28

    def request(self):
        def wire(celsius):
            return round(celsius * 9 / 5 + 32) if self.fahrenheit else celsius

        flags = (0x02 if self.spa else 0x01) | (0 if self.fahrenheit else 0x04) | (0x08 if self.heat else 0) | 0x10
        return [0x0C, flags, wire(self.pool_set_point), wire(self.spa_set_point), wire(self.water)]

    def send(self, content):
        data = frame(JXI, content)
        self.link.to_app(data)
        self.link.from_panel.put(data)

    def run(self):
        self.send([0x00])
        time.sleep(1)
        while True:
            self.send(self.request())
            time.sleep(POLL_PERIOD_S)


def run_all_parts(names):
    command = [sys.executable, str(Path(__file__).resolve()), *sys.argv[1:], "--part"]
    parts = [subprocess.Popen([*command, part], stdout=subprocess.PIPE, text=True) for part in names]
    for part in parts:
        print(part.communicate()[0], flush=True)
    return 1 if any(part.returncode for part in parts) else 0


def free_port():
    with socket.create_server(("127.0.0.1", 0)) as server:
        return server.getsockname()[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--simulate", metavar="PROGRAM", help="heater_bridge_simulator")
    parser.add_argument("--alerts", action="store_true",
                        help="also check the alert heater_fault, which needs a version after 0.18.0-rc.10 (2 minutes)")
    parser.add_argument("--replay", metavar="LOG", type=Path, help="play this log of bench.py into the app, without a bridge")
    parser.add_argument("--speed", type=float, default=10, help="how much faster --replay plays (default: 10)")
    parser.add_argument("--log", type=Path, help="with --part: write the messages of the link to this file, as bench.py does")
    parser.add_argument("--app", metavar="PROGRAM", required=True, help="aqualink-automate")
    parser.add_argument("--recording", type=Path, default=RECORDING)
    parser.add_argument("--part", choices=[*PARTS, *ALERT_PARTS, "pages"], help="only this part. pages: no checks, both web pages stay open")
    options = parser.parse_args()
    if bool(options.simulate) == bool(options.replay):
        parser.error("give either --simulate or --replay")
    if options.log and options.part is None:
        parser.error("--log needs --part")
    if options.replay:
        options.part = "replay"
    if options.part is None:
        sys.exit(run_all_parts([*PARTS, *(ALERT_PARTS if options.alerts else [])]))

    serial = socket.create_server(("127.0.0.1", 0))
    serial.settimeout(30)
    app_port = free_port()
    app_url = f"http://127.0.0.1:{app_port}"
    folder = tempfile.TemporaryDirectory()
    app = start_app(options.app, serial.getsockname()[1], app_port, folder.name)
    try:
        run(options, serial, app_url)
        print(f"{options.part}: {count_failed()} failed", flush=True)
    finally:
        app.terminate()
        app.wait(15)
        folder.cleanup()
    sys.exit(1 if count_failed() else 0)


def replay(options, link, heaters):
    """Plays a log. It stops at each change of what the heater reports, until the app shows the same."""
    def shown(label):
        heater = heaters()[label]
        return heater.get("heater_running"), len(heater.get("heater_faults") or [])

    reports = HeaterReports()
    last = None
    replies = 0
    wrong = []
    changes = []
    start = first = None
    for line in options.replay.read_text(encoding="utf-8").splitlines():
        entry = json.loads(line)
        if first is None:
            first = entry["t"]
            start = time.monotonic()
        time.sleep(max(0.0, start + (entry["t"] - first) / options.speed - time.monotonic()))
        data = bytes.fromhex(entry.get("from_panel") or entry.get("to_panel") or "")
        link.to_app(data)
        for wanted in reports.push(data):
            replies += 1
            # The app adds the heater when it hears the first request, so it misses the first reply.
            if wanted == last or replies == 1:
                continue
            last = wanted
            changes.append(wanted)
            paused_at = time.monotonic()
            while (found := {label: shown(label) for label in wanted}) != wanted and time.monotonic() - paused_at < 2:
                time.sleep(0.02)
            if found != wanted:
                wrong.append(f"{entry['t'] - first:.1f} s: app {found}, link {wanted}")
            start += time.monotonic() - paused_at
    different = len({str(change) for change in changes})
    check("The log has replies of the heater", replies > 0, f"{replies} replies")
    check("The app agreed with the link after each change", bool(changes) and not wrong,
          f"{len(changes)} changes, {different} different states, {len(wrong)} wrong. {'; '.join(wrong[:3])}")


def run(options, serial, app_url):
    link = Link(serial.accept()[0])

    def heaters():
        with urllib.request.urlopen(f"{app_url}/api/equipment", timeout=5) as answer:
            found = json.load(answer)["devices"].get("heaters", [])
        return {heater["label"]: heater for heater in found}

    def wait(test, limit_s):
        """Waits until the app and the bridge agree, and gives the time, or None."""
        start = time.monotonic()
        while time.monotonic() - start < limit_s:
            try:
                if test():
                    return time.monotonic() - start
            except (KeyError, urllib.error.URLError):
                pass
            time.sleep(0.1)
        return None

    def reports(spa, pool, faults=()):
        shown = heaters()
        return all(
            shown[label].get("heater_running") is running and sorted(shown[label].get("heater_faults") or []) == sorted(faults)
            for label, running in (("Spa Heat", spa), ("Pool Heat", pool)))

    def has_no_report():
        return all(heater.get("heater_running") is None for heater in heaters().values())

    def expect(name, test, limit_s=15):
        took = wait(test, limit_s)
        detail = f"after {took:.1f} s" if took is not None else f"app: {heaters()}  bridge: {state()['report']}"
        check(name, took is not None, detail)
        return took

    for part in frames_of(options.recording):
        link.to_app(part)
        time.sleep(0.002)
    expect("The app knows the heaters of the panel", lambda: {"Pool Heat", "Spa Heat"} <= set(heaters()), 20)
    check("It shows no heater report before the bridge answers", has_no_report())

    if options.replay:
        replay(options, link, heaters)
        return

    log = options.log.open("w", buffering=1, encoding="utf-8") if options.log else None
    bridge = Bench(SimulatedBoard(options.simulate), link, log)
    threading.Thread(target=bridge.read_board, daemon=True).start()
    threading.Thread(target=bridge.read_panel, daemon=True).start()
    bridge.ask(COMMAND, b"source usb", COMMAND)
    server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(bridge))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    board = Board(f"http://127.0.0.1:{server.server_port}")
    print(f"Bridge page: {board.url}   App: {app_url}", flush=True)
    time.sleep(1)

    def state():
        return board.state()["app"]

    def both_off():
        return not state()["heat_pump"]["contact"] and not state()["gas"]["cut_off_closed"]

    # 120 times faster, so the wait of 5 minutes between two starts takes 2.5 s.
    board.send("speed 120")
    board.send("answer 1")
    panel = Panel(link)
    threading.Thread(target=panel.run, daemon=True).start()

    def start_spa_heat():
        panel.spa = panel.heat = True
        expect("Spa heat: the app shows it for the spa only", lambda: reports(spa=True, pool=False))

    print(f"--- {options.part}", flush=True)
    if options.part == "heating":
        expect("Idle: the app shows that the heater does not operate", lambda: reports(spa=False, pool=False))
        start_spa_heat()
        expect("Spa heat: both heaters run", lambda: state()["heat_pump"]["running"] and state()["gas"]["state"] == "firing")
        panel.spa = False
        expect("Pool heat: the app shows it for the pool only, without gas",
               lambda: state()["panel"]["pool"] and not state()["gas"]["wanted"] and reports(spa=False, pool=True))
        panel.spa = panel.fahrenheit = True
        expect("A panel in Fahrenheit gives the same result",
               lambda: 38 < state()["panel"]["spa_set_point"] < 39.5 and reports(spa=True, pool=False))
        panel.heat = False
        expect("Heat off: the app shows no heat", lambda: reports(spa=False, pool=False))

    elif options.part == "faults":
        start_spa_heat()
        board.send("heat_pump_fault refrigerant")
        expect("Heat pump fault: gas heats, and the app shows heat with a fault",
               lambda: reports(spa=True, pool=False, faults=["FieldInterlock"]) and state()["alerts"]["takeover"])
        board.send("gas_fault high_limit")
        expect("Both fail: the app shows no heat and both faults",
               lambda: reports(spa=False, pool=False, faults=["FieldInterlock", "HighLimit"]) and state()["alerts"]["no_heat"])
        for command in ("heat_pump_fault none", "gas_fault none", "reset_gas"):
            board.send(command)
        expect("Repaired: the app clears the faults", lambda: reports(spa=True, pool=False), 30)

        for name, fault in (("does not start", "no_start"), ("sends no data", "no_data")):
            for command in ("spa_heater heat_pump", "takeover 0", f"heat_pump_fault {fault}"):
                board.send(command)
            expect(f"The heat pump {name}: the bridge page shows that nothing heats", lambda: state()["alerts"]["no_heat"], 30)
            expect(f"The heat pump {name}: the app shows a fault too", lambda: heaters()["Spa Heat"]["heater_faults"], 5)
            for command in ("heat_pump_fault none", "spa_heater automatic", "takeover 1"):
                board.send(command)
            expect("Repaired: the app shows heat again", lambda: reports(spa=True, pool=False), 30)

    elif options.part == "link":
        start_spa_heat()
        link.damage_replies = True
        panel.heat = False
        time.sleep(3)
        check("Damaged replies: the app keeps the last good report", reports(spa=True, pool=False))
        link.damage_replies = False
        expect("Good replies again: the app is up to date", lambda: reports(spa=False, pool=False))
        panel.heat = True
        expect("Heat again", lambda: reports(spa=True, pool=False))

        board.send("speed 1")
        board.send("answer 0")
        expect("The bridge goes silent: both contacts open", both_off)
        stale = expect("The app removes the old report", has_no_report, 45)
        check("Not before its 30 s are almost over", stale is not None and stale > 20)
        board.send("speed 120")
        board.send("answer 1")
        expect("The bridge is back: the app shows heat", lambda: reports(spa=True, pool=False), 30)

    elif options.part in ALERT_PARTS:
        def alert():
            with urllib.request.urlopen(f"{app_url}/api/alerts", timeout=5) as answer:
                return next((a["detail"] for a in json.load(answer)["active"] if a["condition"] == "heater_fault"), None)

        start_spa_heat()
        check("No alert without a fault", alert() is None)
        for command in ("spa_heater heat_pump", "takeover 0", f"heat_pump_fault {ALERT_PARTS[options.part]}"):
            board.send(command)
        # The app waits 30 s, and then up to 10 s for its next check.
        raised = expect("The app raises the alert", alert, 50)
        check("Not for a short fault", raised is not None and raised > 28)
        check("It names the heater and the fault", "0x68" in (alert() or "") and "interlock" in (alert() or "").lower(), alert() or "")
        if options.part == "alert-silent":
            board.send("speed 1")
            board.send("answer 0")
            expect("The heater goes silent: the app removes its report", has_no_report, 45)
            time.sleep(12)
            check("The alert stays on", alert() is not None)
            board.send("speed 120")
            board.send("answer 1")
        for command in ("heat_pump_fault none", "spa_heater automatic", "takeover 1"):
            board.send(command)
        expect("Repaired: the alert ends", lambda: alert() is None, 30)

    else:
        start_spa_heat()
        threading.Event().wait()

    health = state()["link"]
    check("No damaged or lost messages at the bridge", 0 == health["damaged"] and 0 == health["dropped"],
          f"{health['polls']} requests, {health['sent']} replies")


if __name__ == "__main__":
    main()
