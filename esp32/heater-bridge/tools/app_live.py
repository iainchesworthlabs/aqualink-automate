#!/usr/bin/env python3
"""Lets the Aqualink Automate app listen to a running bench, and compares it with the link all the time.

    python bench.py --board COM9 --serial-number <serial number> --panel COM5 --listen-port 8091
    python app_live.py --app <aqualink-automate> --listen-port 8091

Then use the emulator, or run emulator_demo.py. Ctrl+C, or --minutes, stops it and prints the result.
The app cannot send anything to the panel: this tool never reads what the app writes.
"""

import argparse
import json
import socket
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

from app_demo import RECORDING, HeaterReports, frames_of, start_app
from board_check import check, count_failed

LONGEST_DELAY_S = 2.0
SILENT_AFTER_S = 30.0  # The app removes a report of a heater that is silent for this time


class Comparison:
    def __init__(self, app_url):
        self.app_url = app_url
        self.lock = threading.Lock()
        self.wanted = None
        self.since = self.heard_at = time.monotonic()
        self.replies = 0
        self.changes = 0
        self.delays = []
        self.wrong = []
        self.silences = 0

    def on_reports(self, reports):
        with self.lock:
            for wanted in reports:
                self.replies += 1
                self.heard_at = time.monotonic()
                # The app adds the heater when it hears the first request, so it misses the first reply.
                if wanted != self.wanted and self.replies > 1:
                    self.wanted = wanted
                    self.since = self.heard_at
                    self.changes += 1

    def shown(self):
        with urllib.request.urlopen(f"{self.app_url}/api/equipment", timeout=5) as answer:
            heaters = json.load(answer)["devices"].get("heaters", [])
        return {h["label"]: (h.get("heater_running"), len(h.get("heater_faults") or [])) for h in heaters
                if h["label"] in ("Pool Heat", "Spa Heat")}

    def watch(self, is_stopped):
        """Looks at the app ten times a second."""
        start = time.monotonic()
        agreed_since = None
        reported = None
        was_silent = False
        while not is_stopped():
            shown = self.shown()
            now = time.monotonic()
            with self.lock:
                wanted, since, heard_at = self.wanted, self.since, self.heard_at
            silent_s = now - heard_at
            if wanted is None:
                pass
            elif silent_s < SILENT_AFTER_S - LONGEST_DELAY_S:
                was_silent = False
                if shown == wanted:
                    if agreed_since != since:
                        agreed_since = since
                        self.delays.append(now - since)
                        print(f"{now - start:7.1f} s  {wanted}  in the app after {now - since:.1f} s", flush=True)
                elif now - since > LONGEST_DELAY_S and reported != since:
                    reported = since
                    self.wrong.append(f"{now - start:.1f} s: app {shown}, link {wanted}")
                    print(f"{now - start:7.1f} s  WRONG  app {shown}, link {wanted}", flush=True)
            elif silent_s > SILENT_AFTER_S + 2 * LONGEST_DELAY_S and not was_silent:
                was_silent = True
                agreed_since = None
                self.silences += 1
                if any(running is not None for running, _ in shown.values()):
                    self.wrong.append(f"{now - start:.1f} s: the app shows an old report of a silent heater")
                print(f"{now - start:7.1f} s  silent heater, app {shown}", flush=True)
            time.sleep(0.1)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--app", required=True, help="aqualink-automate")
    parser.add_argument("--listen-port", type=int, default=8091, help="the same as for bench.py")
    parser.add_argument("--app-port", type=int, default=8092, help="port of the web page of the app")
    parser.add_argument("--minutes", type=float, help="stop after this time")
    parser.add_argument("--recording", type=Path, default=RECORDING, help="gives the app the equipment of a panel")
    options = parser.parse_args()

    bench = socket.create_connection(("127.0.0.1", options.listen_port), timeout=5)
    bench.settimeout(0.5)
    serial = socket.create_server(("127.0.0.1", 0))
    serial.settimeout(30)
    folder = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
    app = start_app(options.app, serial.getsockname()[1], options.app_port, folder.name)
    comparison = Comparison(f"http://127.0.0.1:{options.app_port}")
    stop = threading.Event()
    end = time.monotonic() + options.minutes * 60 if options.minutes else float("inf")
    watcher = threading.Thread(target=comparison.watch, args=(stop.is_set,), daemon=True)
    bench_ended = False
    try:
        link = serial.accept()[0]
        for part in frames_of(options.recording):
            link.sendall(part)
            time.sleep(0.002)
        time.sleep(1)
        check("The app knows the heaters of the panel", {"Pool Heat", "Spa Heat"} <= set(comparison.shown()))
        print(f"App: {comparison.app_url}", flush=True)
        watcher.start()
        reports = HeaterReports()
        while time.monotonic() < end:
            try:
                data = bench.recv(4096)
            except TimeoutError:
                continue
            if not data:
                bench_ended = True
                break
            link.sendall(data)
            comparison.on_reports(reports.push(data))
    except KeyboardInterrupt:
        pass
    finally:
        alive = watcher.is_alive()
        stop.set()
        if alive:
            watcher.join(10)
        app.terminate()
        app.wait(15)
        folder.cleanup()

    print("The bench stopped." if bench_ended else "", flush=True)
    check("The app was watched until the end", alive)
    check("The heater answered", comparison.changes > 0, f"{comparison.replies} replies, {comparison.changes} changes")
    longest = max(comparison.delays, default=0)
    check("The app agreed with the link after each change", not comparison.wrong and bool(comparison.delays),
          f"{len(comparison.delays)} seen in the app, longest delay {longest:.1f} s, {comparison.silences} silences, "
          f"{len(comparison.wrong)} wrong. {'; '.join(comparison.wrong[:3])}")
    sys.exit(1 if count_failed() else 0)


if __name__ == "__main__":
    main()
