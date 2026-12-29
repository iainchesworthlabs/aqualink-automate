#!/usr/bin/env python3
"""Draw the picture that the panel shows while it starts: the logo, the name and the version.

usage: python -I make-start-picture.py <web interface folder> <version> <output folder>

The output is start.ppm without the version, for the first kernel on the card, and version.ppm and version.png with it.
That first kernel does not change in an upgrade, so its version can be old.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

SIZE = 900, 500
LOGO = 480
NAME, GREY = "#f1f5f9", "#94a3b8"


def font(web, size, weight):
    face = ImageFont.truetype(os.path.join(web, "vendor", "fonts", "hanken-3.woff2"), size)
    face.set_variation_by_axes([weight])
    return face


def picture(web, version):
    with Image.open(os.path.join(web, "icons", "icon-maskable-512.png")) as icon:
        logo = icon.convert("RGB").resize((LOGO, LOGO), Image.Resampling.LANCZOS)
    result = Image.new("RGB", SIZE, logo.getpixel((0, 0)))
    result.paste(logo, ((SIZE[0] - LOGO) // 2, -70))
    draw = ImageDraw.Draw(result)
    draw.text((SIZE[0] // 2, 340), "Aqualink Automate", NAME, font(web, 68, 600), anchor="mm")
    draw.text((SIZE[0] // 2, 418), "Starting", NAME, font(web, 36, 400), anchor="mm")
    if version:
        draw.text((SIZE[0] // 2, 470), version, GREY, font(web, 30, 400), anchor="mm")
    return result


def main(web, version, output):
    picture(web, "").save(os.path.join(output, "start.ppm"))
    complete = picture(web, version)
    complete.save(os.path.join(output, "version.ppm"))
    complete.save(os.path.join(output, "version.png"))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
