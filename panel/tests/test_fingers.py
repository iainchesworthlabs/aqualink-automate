"""The panel uses only a touch that is clear, because a false one could switch equipment."""
import pathlib
import sys

import pytest

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "system"))
import fingers  # noqa: E402


def play(*steps):
    """Each step is (milliseconds, fingers that the controller feels). Return what the browser gets, and the touches that ended."""
    found, sent, ended, now = fingers.Fingers(), [], [], 0
    for moment, present in steps:
        while (wait := found.wait(now)) is not None and now + wait < moment / 1000:
            now += wait
            sent += found.step(now, last)[0]
        now, last = moment / 1000, present
        send, end = found.step(now, present)
        sent, ended = sent + send, ended + end
    return sent, [(finger, used) for finger, _, used in ended]


TAP = [("down", 0), ("up", 0)]


def test_a_usual_tap_operates():
    assert play((0, {0: 1}), (100, {})) == (TAP, [(0, True)])


def test_a_very_short_touch_does_nothing():
    assert play((0, {0: 1}), (20, {})) == ([], [(0, False)])


def test_a_second_finger_does_nothing_while_the_first_one_is_there():
    assert play((0, {0: 1}), (50, {0: 1, 1: 2}), (90, {0: 1}), (150, {})) == (TAP, [(1, False), (0, True)])


def test_two_fingers_that_come_together_do_nothing_until_one_goes():
    assert play((0, {0: 1, 1: 2}), (80, {})) == ([], [(0, False), (1, False)])
    assert play((0, {0: 1, 1: 2}), (40, {0: 1}), (150, {})) == (TAP, [(1, False), (0, True)])


def test_a_person_can_type_fast_with_two_fingers():
    sent, _ = play((0, {0: 1}), (80, {0: 1, 1: 2}), (110, {1: 2}), (200, {}))
    assert sent == [("down", 0), ("up", 0), ("down", 1), ("up", 1)]


def test_water_on_the_screen_does_not_stop_the_panel():
    sent, _ = play((0, {0: 1}), (20000, {0: 1, 1: 2}), (20100, {0: 1}))
    assert sent == [("down", 0), ("up", 0), ("down", 1), ("up", 1)]


def test_the_touches_are_only_for_the_touch_test(tmp_path):
    test, seen = str(tmp_path / "test"), str(tmp_path / "seen")
    record = fingers.Record(test, seen)
    record.add((1, 2), 0.1, True)
    assert fingers.watch(True, test, seen) == []
    record.add((3, 4), 0.02, False)
    assert fingers.watch(False, test, seen) == [{"x": 3, "y": 4, "ms": 20, "used": False}]
    assert fingers.watch(True, test, seen) == []


def test_the_calibration_shows_a_touch_beside_its_mark():
    size, screen, marks = (4095, 4095), (1920, 1080), [(0.1, 0.1), (0.9, 0.1), (0.9, 0.9), (0.1, 0.9), (0.5, 0.5)]
    raw = [(1000 + 1600 * x, 900 - 850 * y) for x, y in marks]
    values = fingers.matrix(raw[:4], marks[:4], size)
    assert fingers.miss(values, raw, marks, size, screen) < 1
    raw[4] = (raw[4][0] + 1600 * 0.05, raw[4][1])
    assert fingers.miss(values, raw, marks, size, screen) == pytest.approx(96, abs=1)
