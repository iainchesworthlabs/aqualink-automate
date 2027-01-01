#!/usr/bin/env python3
"""Compare the performance of staged builds on the same machine (Linux only).

Each build directory holds what stage_build.sh collects:

  perfaqualink-automate   the benchmark program
  aqualink-automate       the application
  lib/                    the shared libraries that both need
  commit.txt              the commit that was built

The builds run alternately, so that a slow moment on the machine affects all of them.
The result is a Markdown table (for the job summary) and a JSON file with every
sample. A change is marked only when it is at least MINIMUM_CHANGE_PERCENT and all
samples of one build are above all samples of the other.

--reference adds an older build, which shows a slow rise that is too small to see in one
pull request. A marked rise that reaches its limit in perf-budget.json is a warning
against the base and a notice against the reference. This script reports; it never fails
because a build is slower.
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

BUDGET_FILE = pathlib.Path(__file__).with_name("perf-budget.json")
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


def budget_kind(label, unit):
    """Return the entry of perf-budget.json that applies to a measurement."""
    if unit == "ns":
        return "benchmark"
    if unit == "MiB":
        return "allocated memory"
    return "idle CPU" if label.startswith(SCENARIOS["idle"]) else "replay CPU"


def over_limit(label, unit, base, head, budget):
    """Say whether the build is clearly above the base by at least the limit."""
    base_median = statistics.median(base)
    rise = statistics.median(head) - base_median
    percent = 100.0 * rise / base_median if base_median else 0.0
    limit = budget[budget_kind(label, unit)]
    return (verdict(base, head, percent) == "higher"
            and (percent if limit["unit"] == "%" else rise) >= limit["rise"])


def table_row(label, unit, base, head, budget):
    base_median = statistics.median(base)
    head_median = statistics.median(head)
    change = 100.0 * (head_median - base_median) / base_median if base_median else 0.0
    spread = 100.0 * (max(base) - min(base)) / base_median if base_median else 0.0
    return (f"| {label} | {base_median:,.2f} {unit} | {head_median:,.2f} {unit} "
            f"| {change:+.1f}% | {spread:.1f}% | {verdict(base, head, change)} "
            f"| {'yes' if over_limit(label, unit, base, head, budget) else ''} |")


def commit_of(build):
    try:
        return (build / "commit.txt").read_text().strip()[:10]
    except OSError:
        return "unknown"


def comparison_table(samples, old, budget, notes):
    """Return the Markdown lines that compare this build with an older one."""
    lines = [
        "| Measurement | Before | This build | Change | Spread before | Clear change | Over limit |",
        "|---|---:|---:|---:|---:|---|---|",
    ]
    for (label, unit), sides in samples.items():
        if sides[old] and sides["head"]:
            lines.append(table_row(label, unit, sides[old], sides["head"], budget))
        else:
            notes.append(f"{label}: not available in both the {old} build and this build.")
    return lines


def build_report(builds, samples, notes, budget):
    head = commit_of(builds["head"])
    lines = [
        "## Performance compared with develop",
        "",
        f"Before: `{commit_of(builds['base'])}`. This build: `{head}`. "
        "Lower is better. A slower build does not fail.",
        "",
        *comparison_table(samples, "base", budget, notes),
    ]
    if "reference" in builds:
        lines += [
            "",
            "### Compared with an older build",
            "",
            f"Before: `{commit_of(builds['reference'])}`. This build: `{head}`. "
            "This table shows slow rises that one pull request does not show.",
            "",
            *comparison_table(samples, "reference", budget, notes),
        ]
    limits = ", ".join(f"{kind} {limit['rise']:g}{'' if limit['unit'] == '%' else ' '}{limit['unit']}"
                       for kind, limit in budget.items())
    lines += [
        "",
        "The figures are medians. \"Clear change\" is filled in only when the change is at least "
        f"{MINIMUM_CHANGE_PERCENT:g}% and every sample of one build is above every sample of "
        f"the other. \"Over limit\" is a clear rise of at least: {limits}.",
    ]
    lines += [f"- {note}" for note in notes]
    return "\n".join(lines) + "\n"


def annotations(builds, samples, budget):
    """Return GitHub workflow commands for the measurements that are over their limit."""
    commands = []
    for old, level, name in (("base", "warning", "develop"),
                             ("reference", "notice", "an older build")):
        if old not in builds:
            continue
        slower = [
            f"{label} {statistics.median(sides[old]):,.2f} to "
            f"{statistics.median(sides['head']):,.2f} {unit}"
            for (label, unit), sides in samples.items()
            if sides[old] and sides["head"]
            and over_limit(label, unit, sides[old], sides["head"], budget)]
        if slower:
            commands.append(
                f"::{level} title=Performance rise from {name} "
                f"({commit_of(builds[old])})::{'; '.join(slower)}. See the job summary.")
    return commands


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", required=True, type=pathlib.Path, help="staged base build")
    parser.add_argument("--head", required=True, type=pathlib.Path, help="staged build to judge")
    parser.add_argument("--reference", type=pathlib.Path,
                        help="staged older build, to show a slow rise")
    parser.add_argument("--annotate", action="store_true",
                        help="print GitHub annotations for changes over the limits")
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--min-time", type=float, default=0.05,
                        help="seconds per benchmark repetition")
    parser.add_argument("--app-seconds", type=float, default=8.0,
                        help="seconds per application scenario and round")
    parser.add_argument("--summary", required=True, type=pathlib.Path, help="Markdown output")
    parser.add_argument("--json", required=True, type=pathlib.Path, help="every sample")
    arguments = parser.parse_args()

    builds = {"base": arguments.base.resolve(), "head": arguments.head.resolve()}
    if arguments.reference:
        builds["reference"] = arguments.reference.resolve()
    sides = list(builds)
    budget = json.loads(BUDGET_FILE.read_text())
    samples = {(label, "ns"): {side: [] for side in sides} for label in BENCHMARKS.values()}
    for scenario in SCENARIOS.values():
        for name, unit in APP_FIGURES.values():
            samples[(f"{scenario}: {name}", unit)] = {side: [] for side in sides}
    notes = []
    failed = set()

    for round_number in range(arguments.rounds):
        # Swap the order each round, so that no build always runs first.
        for side in sides if round_number % 2 == 0 else reversed(sides):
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
        {**{side: commit_of(build) for side, build in builds.items()},
         "samples": [{"name": label, "unit": unit, **values}
                     for (label, unit), values in samples.items()]}, indent=2) + "\n")
    report = build_report(builds, samples, notes, budget)
    arguments.summary.write_text(report)
    print(report)
    if arguments.annotate:
        for command in annotations(builds, samples, budget):
            print(command)
    return 0


if __name__ == "__main__":
    sys.exit(main())
