#!/usr/bin/env python3
"""Runs the demonstration with the AquaLink training emulator as the panel, and checks it.

    python emulator_demo.py --emulator-scripts E:\\wt\\emu-unseen-equipment\\scripts

Start bench.py with --panel COM5 first, and then the emulator (up68.sh in the folder above).
The mock heaters run 10 times faster; the panel runs at its normal speed. Takes about 12 minutes.
"""

import argparse
import json
import os
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from board_check import Board, check, count_failed

OUT = Path(__file__).resolve().parent.parent / "demo"
# The heater relays of a Combo panel, as the relay log of the emulator counts them.
HEATER_RELAYS = {9, 15}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--emulator-scripts", type=Path, required=True)
    parser.add_argument("--url", default="http://127.0.0.1:8090")
    options = parser.parse_args()
    OUT.mkdir(exist_ok=True)

    # The helpers of the emulator use paths relative to their own folder.
    sys.path.insert(0, str(options.emulator_scripts))
    os.chdir(options.emulator_scripts)
    import hl

    def relays():
        lines = [line for line in open("../logs/up68.log", errors="replace") if " IO S1" in line]
        return [i for i, b in enumerate(lines[-1].split("relays=")[1][:47].split()) if b != "00"]

    hl.relays = relays
    board = Board(options.url)

    def heater_relays_on():
        return bool(HEATER_RELAYS & set(relays()))

    def save(name):
        """Keeps what the web page and the panel show at this moment."""
        (OUT / f"{name}.json").write_bytes(board.get("state"))
        (OUT / f"{name}-history.json").write_bytes(board.get("history"))
        hl.act("ot", "shot", str(OUT / f"{name}-panel.png"))

    def panel_line(name, wanted, limit_s):
        start = time.monotonic()
        while time.monotonic() - start < limit_s:
            hl.eq()
            if wanted in hl.line(name):
                return time.monotonic() - start
            time.sleep(0.5)
        return None

    def until(test, limit_s):
        start = time.monotonic()
        while time.monotonic() - start < limit_s:
            if test():
                return time.monotonic() - start
            time.sleep(0.2)
        return None

    def both_heat(app):
        return app["heat_pump"]["running"] and app["gas"]["state"] == "firing"

    def both_off(app):
        return not app["heat_pump"]["contact"] and not app["gas"]["wanted"]

    def seconds(value):
        return "never" if value is None else f"after {value:.1f} s"

    for command in ("source usb", "speed 10", "heat_pump_fault none", "gas_fault none", "reset_gas",
                    "spa_heater automatic", "gas_from 39", "answer 1", "reset_link"):
        board.send(command)

    found = board.wait_for(lambda app: app["panel"]["alive"], 60)
    check("The emulator finds the JXi", found is not None, seconds(found))

    print("--- Cold spa, set to 102 F (39 C)", flush=True)
    hl.temps(72, 80, 60)
    hl.on("Spa ")
    hl.on("Spa Heat")
    heats = board.wait_for(both_heat, 90)
    check("Both heaters run", heats is not None, seconds(heats))
    shown = panel_line("Spa Heat", " ON", 30)
    check("The panel shows Spa Heat ON", shown is not None, seconds(shown))
    check("The panel leaves the heating to the JXi", not heater_relays_on(), f"relays {relays()}")
    save("1-both-heat")

    print("--- The heat pump fails", flush=True)
    board.send("heat_pump_fault refrigerant")
    takes_over = board.wait_for(lambda app: app["alerts"]["takeover"] and app["gas"]["state"] == "firing", 20)
    check("Gas takes over", takes_over is not None, seconds(takes_over))
    hl.ui.home()
    time.sleep(12)
    print("    panel:", hl.page(), flush=True)
    save("2-heat-pump-fault")
    board.send("heat_pump_fault none")

    print("--- The gas heater trips its high limit", flush=True)
    board.send("gas_fault high_limit")
    opened = board.wait_for(lambda app: not app["gas"]["cut_off_closed"], 20)
    check("The gas cut-off opens", opened is not None, seconds(opened))
    continues = board.wait_for(lambda app: app["heat_pump"]["running"], 60)
    check("The heat pump continues", continues is not None, seconds(continues))
    time.sleep(12)
    print("    panel:", hl.page(), flush=True)
    save("3-gas-fault")
    board.send("gas_fault none")
    board.send("reset_gas")
    check("Both heaters run again", board.wait_for(both_heat, 120) is not None)

    print("--- The board stops answering", flush=True)
    board.send("answer 0")
    opens = board.wait_for(both_off, 5)
    check("Both contacts open", opens is not None, seconds(opens))
    takes_back = until(heater_relays_on, 40)
    check("The panel takes its own heater relay back", takes_back is not None, seconds(takes_back))
    board.send("answer 1")
    gives_back = until(lambda: not heater_relays_on(), 60)
    check("The panel gives the heating to the JXi again", gives_back is not None, seconds(gives_back))
    check("Both heaters run again", board.wait_for(both_heat, 120) is not None)

    print("--- The spa is warm, 105 F", flush=True)
    hl.temps(105, 80, 60)
    stops = board.wait_for(both_off, 30)
    check("Both heaters stop together", stops is not None, seconds(stops))
    hl.temps(90, 80, 60)
    check("Both heaters run again when it is cold", board.wait_for(both_heat, 120) is not None)

    print("--- Spa off while it heats", flush=True)
    hl.eq()
    hl.ui.go("Spa  ")
    stops = board.wait_for(both_off, 10)
    check("Both heaters stop together", stops is not None, seconds(stops))
    time.sleep(5)
    print("    panel:", hl.page(), flush=True)
    save("4-cooldown")
    cooled = until(lambda: not relays(), 330)
    check("The panel cools both heaters down", cooled is not None and cooled > 240, f"pump off {seconds(cooled)}")

    link = board.state()["app"]["link"]
    print("link:", json.dumps({k: v for k, v in link.items()}), flush=True)
    check("No late replies, no damaged messages", 0 == link["dropped"] and 0 == link["damaged"])
    board.send("speed 1")
    print(f"{count_failed()} failed")
    sys.exit(1 if count_failed() else 0)


if __name__ == "__main__":
    main()
