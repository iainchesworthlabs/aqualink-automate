#!/usr/bin/python3
"""Ask for a touch at four marks and print the matrix that maps the touch controller to the screen.

usage: calibrate.py <file for the matrix>

The marks are drawn straight on the frame buffer. Without a touch in time, the program writes nothing.
"""
import re
import select
import sys
import time

import evdev
from evdev import ecodes

WAIT = 45
SIZE = 60


def screen():
    base = "/sys/class/graphics/fb0/"
    width, height = re.search(r"(\d+)x(\d+)", open(base + "modes").read()).groups()
    return int(width), int(height), int(open(base + "stride").read())


def mark(position, colour, stride):
    """Draw a cross. position is in pixels."""
    x, y = position
    y += int(open("/sys/class/graphics/fb0/pan").read().split(",")[1])  # The console can move the picture.
    with open("/dev/fb0", "r+b", buffering=0) as buffer:
        for row in range(max(0, y - SIZE), y + SIZE):
            wide = abs(row - y) < 6
            half = SIZE if wide else 6
            buffer.seek(row * stride + (x - half) * 4)
            buffer.write(colour * (2 * half))


def say(text):
    columns = screen()[0] // 16  # The console font is 16 pixels wide.
    with open("/dev/tty1", "w") as console:
        console.write("\033[2J\033[14;1H" + "\n\n".join(line.center(columns) for line in text))
    print(" / ".join(text), flush=True)


def touch_device():
    for path in evdev.list_devices():
        device = evdev.InputDevice(path)
        if ecodes.ABS_MT_POSITION_X in dict(device.capabilities().get(ecodes.EV_ABS, [])):
            return device
    return None


def read_touch(device, last):
    """Return the middle position of one touch, after the finger goes up, or None.

    The device reports a value only when it changes, so last keeps the position between touches.
    """
    end, points, down = time.monotonic() + WAIT, [], False
    while time.monotonic() < end:
        if not select.select([device], [], [], 0.5)[0]:
            continue
        for event in device.read():
            if event.type == ecodes.EV_ABS and event.code == ecodes.ABS_MT_POSITION_X:
                last["x"] = event.value
            elif event.type == ecodes.EV_ABS and event.code == ecodes.ABS_MT_POSITION_Y:
                last["y"] = event.value
            elif event.type == ecodes.EV_ABS and event.code == ecodes.ABS_MT_TRACKING_ID:
                down = event.value >= 0
            elif event.type == ecodes.EV_SYN and event.code == ecodes.SYN_REPORT:
                if down and len(last) == 2:
                    points.append((last["x"], last["y"]))
                elif not down and points:
                    return tuple(sorted(values)[len(points) // 2] for values in zip(*points))
    return None


def solve(rows, wanted):
    """Least squares for wanted = a * x + b * y + c."""
    table = [[sum(r[i] * r[j] for r in rows) for j in range(3)] + [sum(r[i] * w for r, w in zip(rows, wanted))]
             for i in range(3)]
    for i in range(3):
        best = max(range(i, 3), key=lambda r: abs(table[r][i]))
        table[i], table[best] = table[best], table[i]
        if abs(table[i][i]) < 1e-9:
            raise ValueError("the four touches are not at four places")
        for r in range(3):
            if r != i:
                factor = table[r][i] / table[i][i]
                table[r] = [a - factor * b for a, b in zip(table[r], table[i])]
    return [table[i][3] / table[i][i] for i in range(3)]


def matrix(raw, targets, size):
    """raw and size are in units of the controller, targets are parts of the screen (0 to 1)."""
    rows = [(x / size[0], y / size[1], 1.0) for x, y in raw]
    result = [solve(rows, [t[axis] for t in targets]) for axis in (0, 1)]
    error = max(abs(sum(a * b for a, b in zip(result[axis], row)) - target[axis])
                for row, target in zip(rows, targets) for axis in (0, 1))
    return result[0] + result[1], error


def main(output):
    device = touch_device()
    if not device:
        print("no touch device", flush=True)
        return
    axes = dict(device.capabilities()[ecodes.EV_ABS])
    size = axes[ecodes.ABS_MT_POSITION_X].max, axes[ecodes.ABS_MT_POSITION_Y].max
    print("touch device %s, range %s" % (device.name, size), flush=True)
    width, height, stride = screen()
    targets = [(0.1, 0.1), (0.9, 0.1), (0.9, 0.9), (0.1, 0.9)]
    last = {}
    for attempt in (1, 2):
        raw = []
        for number, target in enumerate(targets, 1):
            say(["Touch the middle of the white cross.", "Mark %d of 4" % number])
            place = round(target[0] * width), round(target[1] * height)
            mark(place, b"\xff\xff\xff\xff", stride)
            point = read_touch(device, last)
            mark(place, b"\x00\x00\x00\xff", stride)
            print("mark %d at %s: controller %s" % (number, target, point), flush=True)
            if not point:
                say(["No touch was seen. The dashboard starts now."])
                return
            raw.append(point)
            time.sleep(0.4)
        try:
            values, error = matrix(raw, targets, size)
        except ValueError as problem:
            values, error = None, 1.0
            print(problem, flush=True)
        print("attempt %d: matrix %s, largest error %.3f" % (attempt, values, error), flush=True)
        if error < 0.05:
            with open(output, "w") as file:
                file.write(" ".join("%.6f" % value for value in values))
            say(["Touch is ready. The dashboard starts now."])
            return
    say(["The touches did not fit. The dashboard starts now."])


if __name__ == "__main__":
    main(sys.argv[1])
