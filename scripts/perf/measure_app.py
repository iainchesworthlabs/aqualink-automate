#!/usr/bin/env python3
"""Measure the CPU time and memory of the whole application (Linux only).

Three scenarios run the real binary for a fixed time:

  iaqualink  replay of a recorded iAqualink session at ten times bus speed
  onetouch   replay of a recorded OneTouch session at ten times bus speed
  idle       connected to a serial server that never sends a byte

Each scenario reports the CPU time that the process used after a warm-up, as
milliseconds per second, its peak resident memory, which includes start-up, and the
anonymous memory that it holds at the end. The figures come from the kernel's own accounting for the process, so nothing
runs inside the application while it is being measured.

The results are written as JSON:

  {"iaqualink": [{"cpu_ms_per_s": 12.3, "peak_rss_mib": 34.5,
                  "anonymous_mib": 6.7}, ...], ...}
"""

import argparse
import contextlib
import ctypes
import json
import os
import pathlib
import signal
import socket
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "test" / "fixtures"

REPLAY_CAPTURES = {
    "iaqualink": FIXTURES / "iaq_chlorinator_set.cap",
    "onetouch": FIXTURES / "onetouch_chlorinator.cap",
}
SCENARIOS = [*REPLAY_CAPTURES, "idle"]

# --replay-filename is rejected unless every channel has an explicit level. Keep
# in step with LOG_CHANNELS in playwright.config.ts. "error" keeps the cost of
# writing log lines out of the figures.
LOG_CHANNELS = [
    "main", "certificates", "coroutines", "developer", "devices", "equipment",
    "exceptions", "messages", "mqtt", "navigation", "options", "platform",
    "profiling", "protocol", "scraping", "serial", "signals", "web",
]

# Ten times bus speed makes decoding, not the frame loop, the larger part of the
# CPU time. One capture then lasts under a second, so it is repeated: 40 copies
# of the shorter one last about 24 s, longer than the warm-up plus MAXIMUM_SECONDS.
REPLAY_SPEED = "10"
CAPTURE_COPIES = 40
MAXIMUM_SECONDS = 20.0

WARM_UP_SECONDS = 2.0
SHUTDOWN_TIMEOUT_SECONDS = 15

PR_SET_THP_DISABLE = 41  # linux/prctl.h
LIBC = ctypes.CDLL(None, use_errno=True)


class MeasurementError(RuntimeError):
    """The application did not run for the whole measurement."""


@contextlib.contextmanager
def silent_serial_server():
    """Listen on a loopback port. Connections are accepted by the kernel and stay quiet."""
    with socket.create_server(("127.0.0.1", 0)) as server:
        yield server.getsockname()[1]


def free_port():
    with socket.create_server(("127.0.0.1", 0)) as server:
        return server.getsockname()[1]


def cpu_nanoseconds(pid):
    """Return the run time of all threads. schedstat counts in ns, /proc/PID/stat in 10 ms."""
    total = 0
    for thread in pathlib.Path(f"/proc/{pid}/task").iterdir():
        with contextlib.suppress(FileNotFoundError, ProcessLookupError):
            total += int((thread / "schedstat").read_text().split()[0])
    if total == 0:
        raise MeasurementError(f"/proc/{pid}/task/*/schedstat gave no run time")
    return total


def memory_figures(pid):
    """Return the peak resident memory and the current anonymous memory, in MiB.

    Peak resident memory is what a small machine must have free. It includes mapped
    program files, and how much of those the kernel maps varies by about 0.5 MiB for
    identical builds. Anonymous memory is what the application itself allocated, so
    it is the figure to compare between builds.

    The ru_maxrss figure of wait4 is no use here: it also counts the memory of this
    script, inherited between fork and exec.
    """
    fields = dict(
        line.split(":", 1)
        for line in pathlib.Path(f"/proc/{pid}/status").read_text().splitlines())
    return {
        "peak_rss_mib": int(fields["VmHWM"].split()[0]) / 1024.0,
        "anonymous_mib": int(fields["RssAnon"].split()[0]) / 1024.0,
    }


def disable_huge_pages():
    """Turn off transparent huge pages for this process and the program that it starts.

    From glibc 2.43, malloc asks for 2 MiB pages on arm64. Allocated memory then moves
    in 2 MiB steps, which hides the difference between two builds.
    """
    if LIBC.prctl(PR_SET_THP_DISABLE, 1, 0, 0, 0) != 0:
        raise OSError(ctypes.get_errno(), "prctl(PR_SET_THP_DISABLE) failed")


def wait_for_exit(pid, timeout_seconds):
    """Reap the process and return its wait status, or None on timeout."""
    deadline = time.monotonic() + timeout_seconds
    while True:
        reaped, status = os.waitpid(pid, os.WNOHANG)
        if reaped == pid:
            return status
        if time.monotonic() >= deadline:
            return None
        time.sleep(0.05)


def run_once(exe, source_arguments, seconds, environment):
    command = [
        str(exe),
        "--http-port", str(free_port()),
        "--disable-https",
        "--address", "127.0.0.1",
        "--doc-root", str(ROOT / "assets" / "web"),
        "--jandy-disable-emulation",
        *source_arguments,
    ]
    for channel in LOG_CHANNELS:
        command += [f"--loglevel-{channel}", "error"]

    with tempfile.TemporaryDirectory() as work_dir, tempfile.TemporaryFile() as output:
        process = subprocess.Popen(
            command, cwd=work_dir, env=environment, stdout=output, stderr=subprocess.STDOUT,
            preexec_fn=disable_huge_pages)

        figures = {}
        finished = wait_for_exit(process.pid, WARM_UP_SECONDS)
        if finished is None:
            window_start, cpu_start = time.monotonic(), cpu_nanoseconds(process.pid)
            finished = wait_for_exit(process.pid, seconds)
        ran_to_the_end = finished is None
        if ran_to_the_end:
            cpu_used = cpu_nanoseconds(process.pid) - cpu_start
            figures["cpu_ms_per_s"] = cpu_used / 1e6 / (time.monotonic() - window_start)
            figures.update(memory_figures(process.pid))

            process.send_signal(signal.SIGTERM)
            finished = wait_for_exit(process.pid, SHUTDOWN_TIMEOUT_SECONDS)
            if finished is None:
                process.kill()
                finished = wait_for_exit(process.pid, SHUTDOWN_TIMEOUT_SECONDS)

        # The child is already reaped; tell Popen so that it does not warn or wait.
        process.returncode = os.waitstatus_to_exitcode(finished)

        if not ran_to_the_end or process.returncode != 0:
            output.seek(0)
            tail = output.read().decode(errors="replace")[-2000:]
            when = "at shutdown" if ran_to_the_end else "before the measurement ended"
            raise MeasurementError(
                f"{exe} exited {when} with {process.returncode}. Last output:\n{tail}")

    return figures


def measure(exe, scenario, seconds, environment=None):
    """Run one scenario once and return its figures."""
    if scenario == "idle":
        with silent_serial_server() as port:
            return run_once(
                exe, ["--remote-serial-port", f"127.0.0.1:{port}"], seconds, environment)

    with tempfile.NamedTemporaryFile(suffix=".cap") as capture:
        capture.write(REPLAY_CAPTURES[scenario].read_bytes() * CAPTURE_COPIES)
        capture.flush()
        # Builds up to 0.18.0 need --profiler for a replay. No measured build contains VTune, so
        # this keeps each profiler off.
        return run_once(
            exe,
            ["--dev-mode", "--profiler", "vtune",
             "--replay-filename", capture.name, "--replay-speed", REPLAY_SPEED],
            seconds, environment)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", required=True, type=pathlib.Path)
    parser.add_argument("--out", required=True, type=pathlib.Path)
    parser.add_argument("--seconds", type=float, default=6.0,
                        help=f"measured time per sample, at most {MAXIMUM_SECONDS:g}")
    parser.add_argument("--samples", type=int, default=3, help="samples per scenario")
    parser.add_argument("--scenario", action="append", choices=SCENARIOS,
                        help="measure only this scenario (repeatable)")
    arguments = parser.parse_args()
    if not 0 < arguments.seconds <= MAXIMUM_SECONDS:
        parser.error(f"--seconds must be above 0 and at most {MAXIMUM_SECONDS:g}")

    results = {}
    try:
        for scenario in arguments.scenario or SCENARIOS:
            results[scenario] = [
                measure(arguments.exe.resolve(), scenario, arguments.seconds)
                for _ in range(arguments.samples)]
            for sample in results[scenario]:
                print(f"{scenario:<10} {sample['cpu_ms_per_s']:8.2f} ms CPU/s "
                      f"{sample['peak_rss_mib']:8.1f} MiB peak "
                      f"{sample['anonymous_mib']:8.2f} MiB anonymous", flush=True)
    except MeasurementError as error:
        print(error, file=sys.stderr)
        return 1

    arguments.out.write_text(json.dumps(results, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
