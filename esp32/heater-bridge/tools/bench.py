#!/usr/bin/env python3
"""Joins the heater bridge board to the AquaLink emulator, and shows its web page on this PC.

    python bench.py --board COM9 --serial-number AC:EB:E6:DB:4C:40 --panel COM5
    python bench.py --simulate <path of heater_bridge_simulator>

The web page is on http://127.0.0.1:8090 and only this PC can open it. Needs pyserial for a board.

NEVER give the port of the real pool link to --panel. The tool accepts only the port that
--panel-allowed names (COM5, one end of the virtual pair of the emulator).
"""

import argparse
import json
import queue
import socket
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

BUS, STATE, COMMAND, TRACE, TRACE_REQUEST, HISTORY = range(6)
MAGIC = b"\xa5\x5a"
PAGE = Path(__file__).resolve().parent.parent / "web" / "index.html"


def packet(channel, payload=b""):
    header = bytes([channel, len(payload) & 0xFF, len(payload) >> 8])
    return MAGIC + header + payload + bytes([sum(header + payload) & 0xFF])


class PacketReader:
    """Finds packets in a stream that can also hold other text, such as that of the boot loader."""

    def __init__(self):
        self.buffer = bytearray()

    def push(self, data):
        self.buffer += data
        while True:
            start = self.buffer.find(MAGIC)
            if start < 0:
                del self.buffer[:-1]
                return
            del self.buffer[:start]
            if len(self.buffer) < 5:
                return
            size = self.buffer[3] | self.buffer[4] << 8
            if size > 8192:
                del self.buffer[:2]
                continue
            if len(self.buffer) < size + 6:
                return
            content = bytes(self.buffer[2 : size + 5])
            if sum(content) & 0xFF != self.buffer[size + 5]:
                del self.buffer[:2]
                continue
            del self.buffer[: size + 6]
            yield content[0], content[3:]


class SerialBoard:
    def __init__(self, port, serial_number):
        import serial
        from serial.tools import list_ports

        # Port numbers can change, so the serial number decides if this is the right board.
        found = {p.device.upper(): p for p in list_ports.comports()}.get(port.upper())
        if found is None or (found.serial_number or "").upper() != serial_number.upper():
            sys.exit(f"{port} is not the board with the serial number {serial_number}. Nothing was opened.")
        self.port = serial.Serial(port=None, baudrate=115200, timeout=0.02)
        self.port.port = port
        self.port.dtr = False  # These two lines can reset the board.
        self.port.rts = False
        self.port.open()

    def read(self):
        return self.port.read(self.port.in_waiting or 1)

    def write(self, data):
        self.port.write(data)


class SimulatedBoard:
    def __init__(self, path):
        self.process = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)

    def read(self):
        data = self.process.stdout.read(4096)
        if not data:
            sys.exit("The simulator stopped.")
        return data

    def write(self, data):
        self.process.stdin.write(data)


class Listeners:
    """Gives a copy of the link to each program that connects. What these programs send is never read."""

    def __init__(self, port):
        self.server = socket.create_server(("127.0.0.1", port))
        self.queues = []
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            client = self.server.accept()[0]
            waiting = queue.Queue()
            self.queues.append(waiting)
            threading.Thread(target=self.serve, args=(client, waiting), daemon=True).start()

    def serve(self, client, waiting):
        # A thread for each program, so that a slow one cannot delay the link.
        try:
            while True:
                client.sendall(waiting.get())
        except OSError:
            self.queues.remove(waiting)

    def write(self, data):
        for waiting in list(self.queues):
            waiting.put(data)


class Bench:
    listeners = None

    def __init__(self, board, panel, log):
        self.board = board
        self.panel = panel
        self.log = log
        self.state = b"{}"
        self.state_at = 0.0
        self.write_lock = threading.Lock()
        self.ask_lock = threading.Lock()
        self.answers = {COMMAND: queue.Queue(), TRACE: queue.Queue(), HISTORY: queue.Queue()}

    def send(self, channel, payload=b""):
        with self.write_lock:
            self.board.write(packet(channel, payload))

    def note(self, kind, data):
        if self.log:
            self.log.write(json.dumps({"t": round(time.time(), 4), kind: data}) + "\n")

    def read_board(self):
        reader = PacketReader()
        while True:
            for channel, payload in reader.push(self.board.read()):
                if channel == BUS:
                    if self.panel:
                        self.panel.write(payload)
                    if self.listeners:
                        self.listeners.write(payload)
                    self.note("to_panel", payload.hex(" "))
                elif channel == STATE:
                    self.state = payload
                    self.state_at = time.monotonic()
                elif channel in self.answers:
                    self.answers[channel].put(payload)

    def read_panel(self):
        while True:
            data = self.panel.read(self.panel.in_waiting or 1)
            if data:
                for start in range(0, len(data), 256):
                    self.send(BUS, data[start : start + 256])
                if self.listeners:
                    self.listeners.write(data)
                self.note("from_panel", data.hex(" "))

    def ask(self, channel, payload, answer_channel, until_empty=False):
        with self.ask_lock:
            answers = self.answers[answer_channel]
            while not answers.empty():
                answers.get_nowait()
            self.send(channel, payload)
            result = answers.get(timeout=3)
            if until_empty:
                while part := answers.get(timeout=3):
                    result += part
            return result


def make_handler(bench):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, status, body, kind="application/json"):
            self.send_response(status)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def host_is_local(self):
            return self.headers.get("Host", "").split(":")[0] in ("localhost", "127.0.0.1")

        def do_GET(self):
            try:
                if not self.host_is_local():
                    self.reply(403, b"{}")
                elif self.path == "/":
                    self.reply(200, PAGE.read_bytes(), "text/html; charset=utf-8")
                elif self.path == "/api/state":
                    is_fresh = time.monotonic() - bench.state_at < 3
                    self.reply(200 if is_fresh else 504, bench.state)
                elif self.path == "/api/history":
                    self.reply(200, bench.ask(HISTORY, b"", HISTORY))
                elif self.path == "/api/trace":
                    self.reply(200, bench.ask(TRACE_REQUEST, b"", TRACE, until_empty=True))
                else:
                    self.reply(404, b"{}")
            except queue.Empty:
                self.reply(504, b"{}")

        def do_POST(self):
            # The header stops a page of another site from sending a command.
            if self.path != "/api/command" or not self.host_is_local() or self.headers.get("X-Pin") is None:
                self.reply(403, b"refused", "text/plain")
                return
            size = int(self.headers.get("Content-Length", 0))
            if size > 159:
                self.reply(400, b"too long", "text/plain")
                return
            try:
                result = bench.ask(COMMAND, self.rfile.read(size), COMMAND)
            except queue.Empty:
                self.reply(504, b"no answer from the board", "text/plain")
                return
            self.reply(200 if result == b"ok" else 400, result, "text/plain")

    return Handler


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--board", help="port of the board, such as COM9")
    parser.add_argument("--serial-number", help="USB serial number of the board")
    parser.add_argument("--simulate", metavar="PROGRAM", help="use the simulator instead of a board")
    parser.add_argument("--panel", help="port that the AquaLink emulator can be reached on")
    parser.add_argument("--panel-allowed", default="COM5", help=argparse.SUPPRESS)
    parser.add_argument("--listen-port", type=int, help="give a copy of the link to programs on this PC, such as app_live.py")
    parser.add_argument("--web-port", type=int, default=8090)
    parser.add_argument("--log", type=Path, help="write all messages of the link to this file")
    options = parser.parse_args()

    if bool(options.simulate) == bool(options.board):
        parser.error("give either --board or --simulate")
    if options.board and not options.serial_number:
        parser.error("--board needs --serial-number")
    if options.panel and options.panel.upper() != options.panel_allowed.upper():
        parser.error(f"--panel must be {options.panel_allowed}, the virtual port of the emulator")

    panel = None
    if options.panel:
        import serial

        panel = serial.Serial(options.panel, 9600, timeout=0.005)

    board = SimulatedBoard(options.simulate) if options.simulate else SerialBoard(options.board, options.serial_number)
    log = options.log.open("a", buffering=1, encoding="utf-8") if options.log else None
    bench = Bench(board, panel, log)
    bench.listeners = Listeners(options.listen_port) if options.listen_port else None
    threading.Thread(target=bench.read_board, daemon=True).start()
    if panel:
        threading.Thread(target=bench.read_panel, daemon=True).start()
    bench.ask(COMMAND, b"source usb" if panel else b"source bench", COMMAND)

    print(f"Web page: http://127.0.0.1:{options.web_port}  (Ctrl+C stops)", flush=True)
    server = ThreadingHTTPServer(("127.0.0.1", options.web_port), make_handler(bench))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
