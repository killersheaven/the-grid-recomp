#!/usr/bin/env python3
"""Makes host/title_text_png.h: the notice on The Grid's title screen drawn again, sharp, with our
credit line over it. The notice is DejaVu Sans Bold made narrower: the closest free match, not
the typeface Midway used, which isn't identified. Our line has the style of the game's in-game
text, drawn by us (grid_letters.py). Red: white letters, green: red letters, blue: the shading of
the red ones (128 is plain), and the strength of our line's shadow outside the letters.
The game's own picture is not used here; the places of the words were measured from it.

    make_title_text.py <folder with the DejaVu .ttf files>      (the hub's shared/splash-kit/fonts)

Needs Pillow. To change our line, change OURS and run it again."""
import io
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import grid_letters

OURS = ("RECOMPILED BY ", "KILLERS' HEAVEN", ", 2026")      # the middle part is red
# Midway's notice, word for word: left and right end and baseline in the 512x400 picture, capital height
NOTICE = (("\u00a9", 33.6, 47.4, 380.6, 12.6), ("2000", 52, 96, 380, 10.4), ("MIDWAY", 103, 162, 380, 11),
          ("Amusement", 166, 250.5, 380, 11), ("Games,", 254, 306, 380, 11), ("LLC.", 311, 339, 380, 11),
          ("All", 346, 364, 380, 11), ("rights", 368, 409, 380, 11), ("reserved.", 413, 480, 380, 11))
K, TOP, BOTTOM = 12, 342, 384       # drawn 12 times as fine; the rows it covers

font = ImageFont.truetype(os.path.join(sys.argv[1], "DejaVuSans-Bold.ttf"), 400)
cap = -font.getbbox("H", anchor="ls")[1]
img = Image.new("L", (512 * K, (BOTTOM - TOP) * K))


def put(t, x0, x1, base, high):
    s = high * K / cap
    b = font.getbbox(t, anchor="ls")
    m = Image.new("L", (b[2] - b[0], 600))
    ImageDraw.Draw(m).text((-b[0], 450), t, font=font, fill=255, anchor="ls")
    m = m.resize((round((x1 - x0) * K), round(600 * s)), Image.LANCZOS)
    img.paste(255, (round(x0 * K), round((base - TOP) * K - 450 * s)), m)


for w in NOTICE:
    put(*w)
white = img.point(lambda v: 255 if v > 127 else 0)      # fine enough without greys, and far smaller

# our line, in the game's own style of lettering, the name red. LOOK: "plain" (project default), or
# "shaded": larger, the name lit and shaded like the game's red "CREDITS"
LOOK = "plain"
SIZE, BASE, BOLD = (11, 361, 1.0) if LOOK == "plain" else (14.3, 360, 1.12)      # capital height, baseline
H = 240
line = "".join(OURS)
big = grid_letters.draw(line, H, BOLD)
width = lambda t: sum(grid_letters.SPACE if c == " " else grid_letters.G[c][0] + grid_letters.GAP for c in t) * H
x0 = 0.05 * H + width(OURS[0]) - grid_letters.GAP * H / 2
x1, slant = x0 + width(OURS[1]), grid_letters.SLANT * H
name = Image.new("L", big.size)
ImageDraw.Draw(name).polygon([(x0 + slant * 1.25, 0), (x1 + slant * 1.25, 0), (x1 - slant * 0.3, big.height), (x0 - slant * 0.3, big.height)], fill=255)
soft = big.filter(ImageFilter.GaussianBlur(9))
light = ImageChops.subtract(soft, ImageChops.offset(soft, 14, 18))
dark = ImageChops.subtract(soft, ImageChops.offset(soft, -14, -18))
shade = ImageChops.subtract(ImageChops.add(Image.new("L", big.size, 128), light.point(lambda v: v * 0.3)), dark.point(lambda v: v * 0.3))
if LOOK == "plain":
    shade = Image.new("L", big.size, 128)
size = (round(big.width * SIZE * K / H * 0.96), round(big.height * SIZE * K / H))       # the 512x400 picture is shown 4:3
at = (round(257 * K - size[0] / 2), round((BASE - TOP) * K - 1.25 * SIZE * K))


def layer(m):
    full = Image.new("L", img.size)
    full.paste(m.resize(size, Image.LANCZOS), at)
    return full


ours = layer(big).point(lambda v: 255 if v > 127 else 0)
red = ImageChops.multiply(ours, layer(name).point(lambda v: 255 if v > 127 else 0))
white = ImageChops.lighter(white, ImageChops.subtract(ours, red))
shadow = ImageChops.offset(ours, K, K).filter(ImageFilter.GaussianBlur(K * 0.8)).point(lambda v: v // 32 * 32)
third = Image.composite(layer(shade).point(lambda v: v // 16 * 16), shadow, red)
third.paste(0, (0, 0), white)
buf = io.BytesIO()
Image.merge("RGB", (white, red, third)).save(buf, "PNG", optimize=True)
data = buf.getvalue()
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../host/title_text_png.h"), "w", newline="\n") as f:
    f.write("/* Made by tools/menu/make_title_text.py from DejaVu Sans Bold and grid_letters.py. Do not edit. */\n")
    f.write("static const int TITLE_K = %d, TITLE_TOP = %d, TITLE_BOTTOM = %d;\n" % (K, TOP, BOTTOM))
    f.write("static const unsigned char title_text_png[%d] = {\n" % len(data))
    for i in range(0, len(data), 32):
        f.write(",".join(map(str, data[i:i + 32])) + ",\n")
    f.write("};\n")
print(img.size, len(data), "bytes")
