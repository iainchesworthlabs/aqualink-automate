#!/usr/bin/env python3
"""Checks a real board through bench.py, which must be running: reply time, load, faults, safe stop.

    python board_check.py [--seconds 60] [--url http://127.0.0.1:8090]

It uses the small panel on the board. Nothing else may be connected to the board.
"""

import argparse
import json
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

LONGEST_GAP_US = 10_000
SHORTEST_STOP_MS = 9_500
LONGEST_STOP_MS = 10_500


class Board:
    def __init__(self, url):
        self.url = url

    def get(self, path):
        with urllib.request.urlopen(f"{self.url}/api/{path}", timeout=10) as answer:
            return answer.read()

    def state(self):
        return json.loads(self.get("state"))

    def send(self, command):
        request = urllib.request.Request(f"{self.url}/api/command", data=command.encode(), headers={"X-Pin": ""})
        try:
            urllib.request.urlopen(request, timeout=10).read()
        except urllib.error.HTTPError as error:
            sys.exit(f"The board refused '{command}': {error.read().decode()}")

    def wait_for(self, test, limit_s):
        start = time.monotonic()
        while time.monotonic() - start < limit_s:
            if test(self.state()["app"]):
                return time.monotonic() - start
            time.sleep(0.2)
        return None


failed = 0


def check(name, passed, detail=""):
    global failed
    failed += not passed
    print(f"{'PASS' if passed else 'FAIL'}  {name}  {detail}", flush=True)


def count_failed():
    return failed


def check_link(board, name):
    state = board.state()
    link, info = state["app"]["link"], state["board"]
    wire, reply = link["wire"], link["reply"]
    detail = (
        f"{wire['count']} exchanges, gap seen by the panel {wire['min_us']}/{wire['avg_us']}/{wire['max_us']} us, "
        f"on the board {reply['min_us']}/{reply['avg_us']}/{reply['max_us']} us (min/avg/max), "
        f"{link['dropped']} dropped, {link['bench_no_reply']} without reply, {link['damaged']} damaged, "
        f"idle {info['idle_percent']} %, lowest heap {info['lowest_heap']}"
    )
    check(name, wire["count"] > 50 and wire["min_us"] > 0 and wire["max_us"] <= LONGEST_GAP_US and not link["bench_no_reply"], detail)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--seconds", type=int, default=60)
    parser.add_argument("--url", default="http://127.0.0.1:8090")
    options = parser.parse_args()
    board = Board(options.url)

    for command in ("source bench", "speed 1", "stress 0", "bench_cable 1", "bench_spa 0", "bench_pool_heat 0",
                    "heat_pump_fault none", "gas_fault none", "spa_heater automatic", "spa_litres 1500", "answer 1"):
        board.send(command)

    board.send("reset_link")
    time.sleep(options.seconds)
    check_link(board, "Reply time, quiet")

    # The load test, many requests over USB, and a write to the flash every second.
    board.send("stress 1")
    board.send("reset_link")
    end = time.monotonic() + options.seconds
    writes = 0
    while time.monotonic() < end:
        board.send(f"gas_from {39 + writes % 2}")
        writes += 1
        for _ in range(5):
            board.get("history")
            time.sleep(0.15)
    check_link(board, f"Reply time, full load and {writes} flash writes")
    Path("trace-load.json").write_bytes(board.get("trace"))
    board.send("stress 0")
    board.send("gas_from 39")

    for command in ("speed 120", "bench_water 18", "bench_set_point 39", "bench_spa_heat 1", "bench_spa 1"):
        board.send(command)
    heats = board.wait_for(lambda a: a["heat_pump"]["running"] and a["gas"]["state"] == "firing", 30)
    check("Cold spa: both heaters run", heats is not None)
    check("The panel sees heating", board.wait_for(lambda a: a["bench"]["sees_heating"], 5) is not None)

    board.send("heat_pump_fault refrigerant")
    takes_over = board.wait_for(lambda a: a["alerts"]["takeover"] and a["gas"]["state"] == "firing", 10)
    check("Heat pump fault: gas takes over", takes_over is not None)
    board.send("heat_pump_fault none")

    board.send("speed 1")
    board.send("bench_cable 0")
    stop = board.wait_for(lambda a: not a["heat_pump"]["contact"] and not a["gas"]["cut_off_closed"], 15)
    stop_ms = board.state()["app"]["link"]["stop_after_ms"]
    check("Panel cable out: both contacts open", stop is not None and SHORTEST_STOP_MS <= stop_ms <= LONGEST_STOP_MS,
          f"{stop_ms} ms after the last reply, measured on the board")

    for command in ("bench_cable 1", "bench_spa 0", "bench_spa_heat 0", "speed 1"):
        board.send(command)
    print(f"{failed} failed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
