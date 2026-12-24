#!/usr/bin/env python3
"""Measure how quickly the application answers the panel, and what it costs when idle.

The script starts the application against a stand-in for the RS-485 bus: a TCP server
on the loopback interface. No real panel, adapter or bus is used. It reports:

  * reply time: from sending a status message to an emulated device until its
    acknowledgement arrives, with messages spaced apart so the application is idle
    before each one;
  * idle cost: CPU time and voluntary context switches (wake-ups) per second while the
    bus is silent.

CPU and wake-up figures need Linux, or the `psutil` package on other systems.

Usage: python3 scripts/measure-runtime.py <path to aqualink-automate> [--json]
"""

import argparse
import json
import os
import platform
import random
import socket
import statistics
import subprocess
import sys
import tempfile
import time

DLE, STX, ETX = 0x10, 0x02, 0x03
ONETOUCH_ID = 0x41
STATUS, ACK = 0x02, 0x01


def frame(destination, command, payload):
    body = [DLE, STX, destination, command, *payload]
    body.append(sum(body) & 0xFF)
    escaped = bytes(body[:2])
    for value in body[2:]:
        escaped += bytes([DLE, 0x00]) if value == DLE else bytes([value])
    return escaped + bytes([DLE, ETX])


def process_cost(pid):
    """Return (CPU seconds, voluntary context switches), or None if unavailable."""
    if platform.system() == "Linux":
        with open(f"/proc/{pid}/stat", encoding="ascii") as stat:
            fields = stat.read().rsplit(")", 1)[1].split()
        cpu = (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")
        switches = 0
        for task in os.listdir(f"/proc/{pid}/task"):
            with open(f"/proc/{pid}/task/{task}/status", encoding="ascii") as status:
                switches += sum(int(line.split()[1]) for line in status if line.startswith("voluntary_ctxt_switches"))
        return cpu, switches
    try:
        import psutil
    except ImportError:
        return None
    process = psutil.Process(pid)
    times = process.cpu_times()
    return times.user + times.system, process.num_ctx_switches().voluntary


def drain(connection, seconds):
    deadline = time.monotonic() + seconds
    while (remaining := deadline - time.monotonic()) > 0:
        connection.settimeout(remaining)
        try:
            if not connection.recv(4096):
                sys.exit("The application closed the connection.")
        except socket.timeout:
            return


def reply_time(connection):
    """Send one status message and return the time to its acknowledgement in ms, or None."""
    message = frame(ONETOUCH_ID, STATUS, [0x00] * 5)
    connection.settimeout(1.0)
    start = time.perf_counter()
    connection.sendall(message)
    received = b""
    try:
        while bytes([DLE, STX, 0x00, ACK]) not in received:
            chunk = connection.recv(4096)
            if not chunk:
                sys.exit("The application closed the connection.")
            received += chunk
    except socket.timeout:
        return None
    return (time.perf_counter() - start) * 1000.0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("executable")
    parser.add_argument("--messages", type=int, default=500)
    parser.add_argument("--idle-seconds", type=float, default=15.0)
    parser.add_argument("--json", action="store_true", help="print the result as JSON")
    options = parser.parse_args()

    with socket.create_server(("127.0.0.1", 0)) as server, tempfile.TemporaryDirectory() as directory:
        server.settimeout(30.0)
        with socket.create_server(("127.0.0.1", 0)) as probe:
            http_port = probe.getsockname()[1]
        command = [
            os.path.abspath(options.executable),
            "--remote-serial-port", f"127.0.0.1:{server.getsockname()[1]}", "--rawtcp",
            "--jandy-device-type", "onetouch", "--jandy-device-id", hex(ONETOUCH_ID),
            "--disable-https", "--address", "127.0.0.1", "--http-port", str(http_port),
        ]
        with open(os.path.join(directory, "log.txt"), "w+b") as log:
            application = subprocess.Popen(command, cwd=directory, stdout=log, stderr=subprocess.STDOUT)
            try:
                try:
                    connection, _ = server.accept()
                except socket.timeout:
                    log.seek(0)
                    sys.exit("The application did not connect.\n" + log.read().decode(errors="replace")[-3000:])
                connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                drain(connection, 3.0)

                times = []
                for _ in range(options.messages):
                    # A random gap stops the messages falling into step with a polling loop.
                    time.sleep(random.uniform(0.010, 0.030))
                    times.append(reply_time(connection))

                before, started = process_cost(application.pid), time.monotonic()
                drain(connection, options.idle_seconds)
                after, elapsed = process_cost(application.pid), time.monotonic() - started
            finally:
                application.terminate()
                application.wait(timeout=30)

    answered = sorted(value for value in times if value is not None)
    if not answered:
        sys.exit("The application did not acknowledge any message.")
    result = {
        "platform": platform.platform(),
        "messages": len(times),
        "unanswered": len(times) - len(answered),
        "reply_ms": {
            "median": round(statistics.median(answered), 3),
            "p95": round(answered[int(len(answered) * 0.95)], 3),
            "p99": round(answered[int(len(answered) * 0.99)], 3),
            "max": round(answered[-1], 3),
        },
    }
    if before and after:
        result["idle"] = {
            "cpu_percent": round(100.0 * (after[0] - before[0]) / elapsed, 2),
            "wakeups_per_second": round((after[1] - before[1]) / elapsed, 1),
        }

    if options.json:
        print(json.dumps(result, indent=2))
        return
    print(f"{result['platform']}: {len(answered)} of {len(times)} messages answered")
    print("Reply time (ms): " + ", ".join(f"{name} {value}" for name, value in result["reply_ms"].items()))
    if "idle" in result:
        print(f"Idle: {result['idle']['cpu_percent']} % of one core, {result['idle']['wakeups_per_second']} wake-ups per second")


if __name__ == "__main__":
    main()
