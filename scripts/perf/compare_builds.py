#!/usr/bin/env python3
"""Compare the performance of two staged builds on the same machine (Linux only).

Each build directory holds what stage_build.sh collects:

  perfaqualink-automate   the benchmark program
  aqualink-automate       the application
  lib/                    the shared libraries that both need
  commit.txt              the commit that was built

The two builds run alternately, so that a slow moment on the machine affects both.
The result is a Markdown table (for the job summary) and a JSON file with every
sample. A change is marked only when it is at least MINIMUM_CHANGE_PERCENT and all
samples of one build are above all samples of the other. This script reports; it never
fails because a build is slower.
"""

import argparse
import json
import os
import pathlib
import statistics
import subprocess
import sys

import measure_app

# The benchmarks in the table: name in the Google Benchmark output -> description.
BENCHMARKS = {
    "ProcessMessages_Fixture/MixedWorkload/10": "Mixed bus traffic, 10 batches",
    "ProcessMessages_Fixture/ConsecutiveValid_Status/20": "20 status messages in a row",
    "ProcessMessages_Fixture/ChecksumRecovery/10": "Recovery from 10 bad checksums",
    "Factory_RealisticWorkload_Fixture/RealisticWorkload/1000": "Create 1,000 messages",
    "LatencyTracker_Snapshot_Fixture/GetSnapshot/1000": "Latency snapshot, 1,000 samples",
}

SCENARIOS = {
    "iaqualink": "iAqualink replay",
    "onetouch": "OneTouch replay",
    "idle": "Idle",
}

APP_FIGURES = {
    "cpu_ms_per_s": ("CPU", "ms/s"),
    "anonymous_mib": ("allocated memory", "MiB"),
}

MINIMUM_CHANGE_PERCENT = 2.0

# Interference from other work only ever makes a run slower, so each round repeats
# every benchmark and keeps the fastest result.
REPETITIONS = 5

SIDES = ("base", "head")
NANOSECONDS = {"ns": 1.0, "us": 1e3, "ms": 1e6, "s": 1e9}


def environment_for(build):
    """Load the build's own libraries. LD_LIBRARY_PATH overrides the build-tree RUNPATH."""
    return {**os.environ, "LD_LIBRARY_PATH": str(build / "lib")}


def run_benchmarks(build, min_time):
    """Run the selected benchmarks and return {name: fastest CPU time in ns}."""
    pattern = "^(" + "|".join(BENCHMARKS) + ")$"
    completed = subprocess.run(
        [str(build / "perfaqualink-automate"),
         f"--benchmark_filter={pattern}",
         f"--benchmark_min_time={min_time}s",
         f"--benchmark_repetitions={REPETITIONS}",
         "--benchmark_format=json"],
        env=environment_for(build), stdout=subprocess.PIPE, check=True, timeout=300)
    report = json.loads(completed.stdout)
    fastest = {}
    for entry in report["benchmarks"]:
        if entry["run_type"] == "iteration" and not entry.get("error_occurred"):
            value = entry["cpu_time"] * NANOSECONDS[entry["time_unit"]]
            name = entry["run_name"]
            fastest[name] = min(value, fastest.get(name, value))
    return fastest


def verdict(base, head, change):
    """Name the direction of a clear change, or return an empty string."""
    if abs(change) < MINIMUM_CHANGE_PERCENT:
        return ""
    if min(head) > max(base):
        return "higher"
    if max(head) < min(base):
        return "lower"
    return ""


def table_row(label, unit, base, head):
    base_median = statistics.median(base)
    head_median = statistics.median(head)
    change = 100.0 * (head_median - base_median) / base_median if base_median else 0.0
    spread = 100.0 * (max(base) - min(base)) / base_median if base_median else 0.0
    return (f"| {label} | {base_median:,.2f} {unit} | {head_median:,.2f} {unit} "
            f"| {change:+.1f}% | {spread:.1f}% | {verdict(base, head, change)} |")


def commit_of(build):
    try:
        return (build / "commit.txt").read_text().strip()[:10]
    except OSError:
        return "unknown"


def build_report(builds, samples, notes):
    lines = [
        "## Performance compared with develop",
        "",
        f"Base `{commit_of(builds['base'])}`, this build `{commit_of(builds['head'])}`. "
        "Lower is better. Report only.",
        "",
        "| Measurement | Base | This build | Change | Spread of base | Clear change |",
        "|---|---:|---:|---:|---:|---|",
    ]
    for (label, unit), sides in samples.items():
        if sides["base"] and sides["head"]:
            lines.append(table_row(label, unit, sides["base"], sides["head"]))
        else:
            notes.append(f"{label}: not available in both builds.")
    lines += [
        "",
        "The figures are medians. \"Clear change\" is filled in only when the change is at least "
        f"{MINIMUM_CHANGE_PERCENT:g}% and every sample of one build is above every sample of "
        "the other.",
    ]
    lines += [f"- {note}" for note in notes]
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", required=True, type=pathlib.Path, help="staged base build")
    parser.add_argument("--head", required=True, type=pathlib.Path, help="staged build to judge")
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--min-time", type=float, default=0.05,
                        help="seconds per benchmark repetition")
    parser.add_argument("--app-seconds", type=float, default=8.0,
                        help="seconds per application scenario and round")
    parser.add_argument("--summary", required=True, type=pathlib.Path, help="Markdown output")
    parser.add_argument("--json", required=True, type=pathlib.Path, help="every sample")
    arguments = parser.parse_args()

    builds = {"base": arguments.base.resolve(), "head": arguments.head.resolve()}
    samples = {(label, "ns"): {side: [] for side in SIDES} for label in BENCHMARKS.values()}
    for scenario in SCENARIOS.values():
        for name, unit in APP_FIGURES.values():
            samples[(f"{scenario}: {name}", unit)] = {side: [] for side in SIDES}
    notes = []
    failed = set()

    for round_number in range(arguments.rounds):
        # Swap the order each round, so neither build always runs first.
        for side in SIDES if round_number % 2 == 0 else reversed(SIDES):
            print(f"round {round_number + 1} of {arguments.rounds}: {side}", flush=True)
            for name, value in run_benchmarks(builds[side], arguments.min_time).items():
                samples[(BENCHMARKS[name], "ns")][side].append(value)

            for scenario, scenario_label in SCENARIOS.items():
                if (side, scenario) in failed:
                    continue
                try:
                    figures = measure_app.measure(
                        builds[side] / "aqualink-automate", scenario,
                        arguments.app_seconds, environment_for(builds[side]))
                except measure_app.MeasurementError as error:
                    # For example, an older base that lacks an option used here.
                    print(error, file=sys.stderr)
                    failed.add((side, scenario))
                    notes.append(f"{scenario_label} did not run in the {side} build; "
                                 "see the job log.")
                    continue
                for figure, (name, unit) in APP_FIGURES.items():
                    samples[(f"{scenario_label}: {name}", unit)][side].append(figures[figure])

    arguments.json.write_text(json.dumps(
        {"base": commit_of(builds["base"]), "head": commit_of(builds["head"]),
         "samples": [{"name": label, "unit": unit, **sides}
                     for (label, unit), sides in samples.items()]}, indent=2) + "\n")
    report = build_report(builds, samples, notes)
    arguments.summary.write_text(report)
    print(report)
    return 0


if __name__ == "__main__":
    sys.exit(main())
