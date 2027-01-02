#!/usr/bin/python3
"""Ask for a touch at six marks and write the matrix that maps the touch controller to the screen.

usage: calibrate.py <file for the matrix>

The marks are drawn straight on the frame buffer. Without clear touches that fit together, the program writes nothing.
"""
import re
import select
import sys
import time

import evdev
from evdev import ecodes

from fingers import matrix, miss

WAIT = 45
SIZE = 60
SHORT = 0.08  # Seconds. A usual tap is longer.
LIMIT = 35  # Pixels. Careful touches are not more than 20 pixels beside the mark.
ATTEMPTS = 3
CORNERS = [(0.1, 0.1), (0.9, 0.1), (0.9, 0.9), (0.1, 0.9)]
CHECKS = [(0.5, 0.5), (0.7, 0.3)]  # These do not change the calibration. They show if it is correct.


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


def read_touch(device, places):
    """Return the middle position of one clear touch, after the finger goes up, or None.

    The device reports a value only when it changes, so places keeps the position of each finger between touches.
    """
    end, slot, down, points, clear, begin = time.monotonic() + WAIT, device.absinfo(ecodes.ABS_MT_SLOT).value, set(), [], True, 0
    while time.monotonic() < end:
        if not select.select([device], [], [], 0.5)[0]:
            continue
        for event in device.read():
            place = places.setdefault(slot, {})
            if event.type == ecodes.EV_ABS and event.code == ecodes.ABS_MT_SLOT:
                slot = event.value
            elif event.type == ecodes.EV_ABS and event.code == ecodes.ABS_MT_POSITION_X:
                place["x"] = event.value
            elif event.type == ecodes.EV_ABS and event.code == ecodes.ABS_MT_POSITION_Y:
                place["y"] = event.value
            elif event.type == ecodes.EV_ABS and event.code == ecodes.ABS_MT_TRACKING_ID:
                if not down:
                    points, clear, begin = [], True, event.timestamp()
                (down.add if event.value >= 0 else down.discard)(slot)
            elif event.type == ecodes.EV_SYN and event.code == ecodes.SYN_REPORT:
                clear = clear and len(down) < 2
                points += [(places[finger]["x"], places[finger]["y"]) for finger in down if len(places.get(finger, {})) == 2]
                if not down and points:
                    # A false touch is short, or comes together with the finger.
                    if clear and event.timestamp() - begin >= SHORT:
                        return tuple(sorted(values)[len(points) // 2] for values in zip(*points))
                    print("not a clear touch: %d ms, one finger %s" % ((event.timestamp() - begin) * 1000, clear), flush=True)
                    points = []
    return None


def main(output):
    device = touch_device()
    if not device:
        print("no touch device", flush=True)
        return
    axes = dict(device.capabilities()[ecodes.EV_ABS])
    size = axes[ecodes.ABS_MT_POSITION_X].max, axes[ecodes.ABS_MT_POSITION_Y].max
    print("touch device %s, range %s" % (device.name, size), flush=True)
    width, height, stride = screen()
    places, lines = {}, ["Touch the middle of the white cross with one finger."]
    for attempt in range(1, ATTEMPTS + 1):
        raw = []
        for number, target in enumerate(CORNERS + CHECKS, 1):
            say(lines + ["Mark %d of %d" % (number, len(CORNERS + CHECKS))])
            place = round(target[0] * width), round(target[1] * height)
            mark(place, b"\xff\xff\xff\xff", stride)
            point = read_touch(device, places)
            mark(place, b"\x00\x00\x00\xff", stride)
            print("mark %d at %s: controller %s" % (number, target, point), flush=True)
            if not point:
                say(["No clear touch was seen. The dashboard starts now."])
                return
            raw.append(point)
            time.sleep(0.4)
        try:
            values = matrix(raw[:len(CORNERS)], CORNERS, size)
            distance = miss(values, raw, CORNERS + CHECKS, size, (width, height))
        except ValueError as problem:
            values, distance = None, 9999
            print(problem, flush=True)
        print("attempt %d: matrix %s, largest distance %d pixels" % (attempt, values, distance), flush=True)
        if distance <= LIMIT:
            with open(output, "w") as file:
                file.write(" ".join("%.6f" % value for value in values))
            say(["Touch is ready. The dashboard starts now."])
            return
        lines = ["The touches did not fit together. Please do it again.", "Touch the middle of the white cross with one finger."]
    say(["The touches did not fit together. The dashboard starts now."])


if __name__ == "__main__":
    main(sys.argv[1])
