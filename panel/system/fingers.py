"""Find the real finger in the touches of the controller, and calculate the calibration.

A power adapter with electrical noise makes the touch chip feel more fingers than there are, often in the same row as the
real one. The panel controls pool equipment, so a touch that is not clear must do nothing. Nothing here needs two fingers."""
import json
import os
import time

ALONE = 0.03  # Seconds that one finger must be there alone. The chip sends about 50 positions a second.
STUCK = 15  # A touch this long is not a finger, but for example water. It must not stop the others.
TEST = "/run/panel-touch-test"  # The setup page writes this file again and again while it shows the touch test.
SEEN = "/run/panel-touches"


class Fingers:
    def __init__(self):
        self.since, self.used, self.active, self.stuck = {}, set(), None, set()

    def step(self, now, present):
        """Use the fingers that the controller feels now, {number: identity}. Return what to send on, as ("down" or "up",
        number), and the touches that ended, as (number, seconds, used)."""
        send, ended = [], []
        for finger in [finger for finger in self.since if present.get(finger[0]) != finger[1]]:
            begin = self.since.pop(finger)[0]
            ended.append((finger[0], now - begin, finger in self.used))
            self.used.discard(finger)
            self.stuck.discard(finger)
            if finger == self.active:
                self.active = None
                send.append(("up", finger[0]))
                self.again(now)
        for finger in present.items():
            if finger not in self.since:
                self.since[finger] = [now, now]
                self.stuck |= {other for other, (begin, _) in self.since.items() if now - begin > STUCK}
        if self.active in self.stuck:
            send.append(("up", self.active[0]))
            self.active = None
        there = [finger for finger in self.since if finger not in self.stuck]
        if not self.active and len(there) > 1:
            self.again(now)  # Nobody knows which one is real, so wait until only one is there.
        elif not self.active and there and now - self.since[there[0]][1] >= ALONE:
            self.active = there[0]
            self.used.add(self.active)
            send.append(("down", self.active[0]))
        return send, ended

    def again(self, now):
        for times in self.since.values():
            times[1] = now

    def wait(self, now):
        """Return the seconds until step() must look again without an event, or None."""
        there = [finger for finger in self.since if finger not in self.stuck]
        return max(0, self.since[there[0]][1] + ALONE - now) if not self.active and len(there) == 1 else None


class Record:
    """Give the touches to the touch test, and only to that. They would also show a password on the screen keyboard."""

    def __init__(self, test=TEST, seen=SEEN):
        self.test, self.seen, self.touches = test, seen, []

    def add(self, place, seconds, used):
        try:
            on = time.time() - os.stat(self.test).st_mtime < 5
        except OSError:
            on = False
        if on:
            self.touches = self.touches[-199:] + [{"x": place[0], "y": place[1], "ms": round(seconds * 1000), "used": used}]
            with open(self.seen + ".new", "w") as file:
                json.dump(self.touches, file)
            os.replace(self.seen + ".new", self.seen)
        elif self.touches:
            self.touches = []


def watch(new, test=TEST, seen=SEEN):
    """Ask for the touches, and return them. `new` begins a test."""
    if new:
        for path in (test, seen):
            if os.path.exists(path):
                os.remove(path)
    with open(test, "w"):
        pass
    try:
        with open(seen) as file:
            return json.load(file)
    except (OSError, ValueError):
        return []


def solve(rows, wanted):
    """Least squares for wanted = a * x + b * y + c."""
    table = [[sum(r[i] * r[j] for r in rows) for j in range(3)] + [sum(r[i] * w for r, w in zip(rows, wanted))]
             for i in range(3)]
    for i in range(3):
        best = max(range(i, 3), key=lambda r: abs(table[r][i]))
        table[i], table[best] = table[best], table[i]
        if abs(table[i][i]) < 1e-9:
            raise ValueError("the touches are not at different places")
        for r in range(3):
            if r != i:
                factor = table[r][i] / table[i][i]
                table[r] = [a - factor * b for a, b in zip(table[r], table[i])]
    return [table[i][3] / table[i][i] for i in range(3)]


def matrix(raw, targets, size):
    """Return the matrix from the controller to the screen. raw and size are in units of the controller, targets are parts
    of the screen (0 to 1)."""
    rows = [(x / size[0], y / size[1], 1.0) for x, y in raw]
    return sum((solve(rows, [target[axis] for target in targets]) for axis in (0, 1)), [])


def miss(values, raw, targets, size, screen):
    """Return the largest distance between a touch and its mark, in pixels."""
    found = [(x / size[0], y / size[1], 1.0) for x, y in raw]
    return max(sum(((sum(a * b for a, b in zip(values[3 * axis:], row)) - target[axis]) * screen[axis]) ** 2 for axis in (0, 1)) ** 0.5
               for row, target in zip(found, targets))
