#!/usr/bin/env python3
"""Makes host/menu_font.h: the menu's letters, drawn from DejaVu Sans (free licence, see
tools/menu/LICENSE-DejaVu.txt) as one grey PNG, read by splash_kit.h's PNG reader.

    make_font.py <folder with the DejaVu .ttf files>      (the hub's shared/splash-kit/fonts)

Rows of the picture: sizes 5, 3 and 2 of menu.cpp's text(), ASCII 32-126 and the (c) sign.
Needs Pillow."""
import io
import os
import sys

from PIL import Image, ImageDraw, ImageFont

ROWS = (("DejaVuSans-Bold.ttf", 40), ("DejaVuSans-Bold.ttf", 25), ("DejaVuSans.ttf", 19))
CHARS = [chr(c) for c in range(32, 127)] + ["\u00a9"]

fonts = [ImageFont.truetype(os.path.join(sys.argv[1], n), s) for n, s in ROWS]
adv = [[round(f.getlength(c)) for c in CHARS] for f in fonts]
high = [sum(f.getmetrics()) for f in fonts]
# room between letters: J reaches well past its place
img = Image.new("L", (max(sum(a) + 12 * len(a) for a in adv), sum(high)))
d = ImageDraw.Draw(img)
y, at = 0, []
for f, a, h in zip(fonts, adv, high):
    x, xs = 6, []
    for c, w in zip(CHARS, a):
        d.text((x, y), c, font=f, fill=255)
        xs.append(x)
        x += w + 12
    at.append(xs)
    y += h
buf = io.BytesIO()
img.convert("RGB").save(buf, "PNG", optimize=True)
data = buf.getvalue()
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../host/menu_font.h")
with open(out, "w", newline="\n") as f:
    f.write("/* Made by tools/menu/make_font.py from DejaVu Sans. Do not edit. */\n")
    f.write("static const int FONT_HIGH[3] = { %s };\n" % ", ".join(map(str, high)))
    for name, t in (("FONT_AT", at), ("FONT_WIDE", adv)):
        f.write("static const short %s[3][%d] = {\n" % (name, len(CHARS)))
        for r in t:
            f.write("{ " + ", ".join(map(str, r)) + " },\n")
        f.write("};\n")
    f.write("static const unsigned char font_png[%d] = {\n" % len(data))
    for i in range(0, len(data), 32):
        f.write(",".join(map(str, data[i:i + 32])) + ",\n")
    f.write("};\n")
print(img.size, len(data), "bytes")
