"""Tests for the limits in compare_builds.py."""

import json
import pathlib
import unittest

import compare_builds

BUDGET = json.loads(compare_builds.BUDGET_FILE.read_text())
BUILDS = {side: pathlib.Path("/none") for side in ("base", "head", "reference")}


def samples(median, spread_percent=1.0):
    return [median * (1 + spread_percent / 100.0 * step) for step in (-0.5, 0, 0.5)]


class OverLimitTests(unittest.TestCase):

    def check(self, label, unit, base, head):
        return compare_builds.over_limit(label, unit, base, head, BUDGET)

    def test_rise_above_the_limit(self):
        self.assertTrue(self.check("Create", "ns", samples(100), samples(112)))
        self.assertTrue(self.check("Idle: allocated memory", "MiB", samples(2.0), samples(2.3)))

    def test_rise_below_the_limit(self):
        self.assertFalse(self.check("Create", "ns", samples(100), samples(108)))
        self.assertFalse(self.check("OneTouch replay: CPU", "ms/s", samples(40), samples(45)))

    def test_fall_is_never_over_the_limit(self):
        self.assertFalse(self.check("Create", "ns", samples(100), samples(50)))

    def test_rise_with_overlapping_samples_is_not_clear(self):
        self.assertFalse(self.check("Create", "ns", samples(100, 40), samples(115, 40)))

    def test_idle_cpu_limit_is_not_a_percentage(self):
        self.assertFalse(self.check("Idle: CPU", "ms/s", samples(0.3), samples(0.6)))
        self.assertTrue(self.check("Idle: CPU", "ms/s", samples(0.3), samples(1.5)))


class AnnotationTests(unittest.TestCase):

    def test_levels(self):
        figures = {("Create", "ns"): {
            "base": samples(100), "head": samples(120), "reference": samples(90)}}
        commands = compare_builds.annotations(BUILDS, figures, BUDGET)
        self.assertEqual([command.split(" ")[0] for command in commands],
                         ["::warning", "::notice"])

    def test_nothing_over_the_limit(self):
        figures = {("Create", "ns"): {
            "base": samples(100), "head": samples(101), "reference": []}}
        self.assertEqual(compare_builds.annotations(BUILDS, figures, BUDGET), [])


if __name__ == "__main__":
    unittest.main()
