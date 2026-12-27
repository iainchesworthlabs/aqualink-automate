#!/usr/bin/python3
"""Give the browser corrected finger positions.

usage: touchmap.py <file with the matrix>

Near the edges the touch controller reports a finger too far out, also outside the screen, and then the window
never gets the touch. This program takes the touches of the controller, corrects them and sends them on as a second
touch device, "panel touch". When the program ends, the controller works again on its own.
"""
import sys

import evdev
from evdev import AbsInfo, UInput, ecodes as e

NAME = "panel touch"
WIDTH, HEIGHT = 1920, 1080
# Measured on the panel: a finger on 54 reports about 29, on 30 about 6, and from 100 on the position is correct.
EDGE, PUSH, STEEP = 100, 25, 80
MARGIN = 2
ROTATION = "/run/panel-rotation"


def edge(position):
    """Move a position near the top or left edge back to the finger."""
    return position + PUSH * min(1, max(0, EDGE - position) / STEEP)


def corrected(raw, size, matrix):
    """Change a position of the controller to a pixel on the screen."""
    u, v = raw[0] / size[0], raw[1] / size[1]
    a, b, c, d, f, g = matrix
    x, y = edge((a * u + b * v + c) * WIDTH), edge((d * u + f * v + g) * HEIGHT)
    return (round(min(WIDTH - 1 - MARGIN, max(MARGIN, x))), round(min(HEIGHT - 1 - MARGIN, max(MARGIN, y))))


def rotation():
    try:
        with open(ROTATION) as file:
            return int(file.read())
    except (OSError, ValueError):
        return 0


def turned(place, degrees):
    """Turn a position with the picture. The axes keep their range, so a vertical picture stretches them."""
    u, v = place[0] / WIDTH, place[1] / HEIGHT
    u, v = {90: (1 - v, u), 180: (1 - u, 1 - v), 270: (v, 1 - u)}.get(degrees, (u, v))
    return min(WIDTH - 1, round(u * WIDTH)), min(HEIGHT - 1, round(v * HEIGHT))


def controller():
    for path in evdev.list_devices():
        device = evdev.InputDevice(path)
        if device.name != NAME and e.ABS_MT_POSITION_X in dict(device.capabilities().get(e.EV_ABS, [])):
            return device
    return None


def main(file):
    matrix = [float(value) for value in open(file).read().split()]
    device = controller()
    axes = dict(device.capabilities()[e.EV_ABS])
    size = axes[e.ABS_MT_POSITION_X].max + 1, axes[e.ABS_MT_POSITION_Y].max + 1
    device.grab()
    fingers = axes[e.ABS_MT_SLOT].max + 1
    x, y = AbsInfo(0, 0, WIDTH - 1, 0, 0, 5), AbsInfo(0, 0, HEIGHT - 1, 0, 0, 5)
    out = UInput({e.EV_KEY: [e.BTN_TOUCH], e.EV_ABS: [
        (e.ABS_X, x), (e.ABS_Y, y), (e.ABS_MT_SLOT, AbsInfo(0, 0, fingers - 1, 0, 0, 0)),
        (e.ABS_MT_TRACKING_ID, AbsInfo(0, 0, 65535, 0, 0, 0)), (e.ABS_MT_POSITION_X, x), (e.ABS_MT_POSITION_Y, y),
    ]}, name=NAME, input_props=[e.INPUT_PROP_DIRECT])
    print("corrects %s, range %s, %d fingers" % (device.name, size, fingers), flush=True)

    # The controller reports a value only when it changes, so each slot keeps its last position.
    raw = [[0, 0] for _ in range(fingers)]
    down, changed, lost = {}, {}, False
    slot, touching, degrees = 0, False, 0
    for event in device.read_loop():
        if event.type == e.EV_ABS and event.code == e.ABS_MT_SLOT:
            slot = event.value
        elif event.type == e.EV_ABS and event.code in (e.ABS_MT_POSITION_X, e.ABS_MT_POSITION_Y):
            raw[slot][event.code == e.ABS_MT_POSITION_Y] = event.value
            changed.setdefault(slot, None)
        elif event.type == e.EV_ABS and event.code == e.ABS_MT_TRACKING_ID:
            changed[slot] = event.value
        elif event.type == e.EV_SYN and event.code == e.SYN_DROPPED:
            lost = True
        elif event.type == e.EV_SYN and event.code == e.SYN_REPORT:
            if lost:
                # Some events are missing, so lift all fingers. The next touch is correct again.
                changed, lost = {number: -1 for number in down}, False
            if not down:
                degrees = rotation()
            for number, identity in changed.items():
                if identity is None and number not in down:
                    continue
                out.write(e.EV_ABS, e.ABS_MT_SLOT, number)
                if identity == -1:
                    if down.pop(number, None) is not None:
                        out.write(e.EV_ABS, e.ABS_MT_TRACKING_ID, -1)
                    continue
                if identity is not None:
                    down[number] = identity
                    out.write(e.EV_ABS, e.ABS_MT_TRACKING_ID, identity)
                place = turned(corrected(raw[number], size, matrix), degrees)
                out.write(e.EV_ABS, e.ABS_MT_POSITION_X, place[0])
                out.write(e.EV_ABS, e.ABS_MT_POSITION_Y, place[1])
                if number == min(down):
                    out.write(e.EV_ABS, e.ABS_X, place[0])
                    out.write(e.EV_ABS, e.ABS_Y, place[1])
            if bool(down) != touching:
                touching = bool(down)
                out.write(e.EV_KEY, e.BTN_TOUCH, int(touching))
            if changed:
                out.syn()
            changed = {}


if __name__ == "__main__":
    main(sys.argv[1])
