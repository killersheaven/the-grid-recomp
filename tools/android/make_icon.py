"""The Grid's icons: the game's own title screen logo, from the player's own ROMs.

Runs the PC build without a window as far as the title screen and makes a square picture of
it: the oval "The Grid" logo on the game's green number grid, darker towards the corners.
The pictures are game art made from the ROMs, so they stay in build-android/ (git-ignored).
Used by build_apk.py --roms.
"""
import math
import os
import shutil
import struct
import subprocess
import zlib

SCRIPT = "3700 start 10\n4750 start 10\n"    # past the first-start screens, then the title
FRAME = 5050
W, H = 512, 352                                 # the rows below hold the copyright line
CX, CY, RX, RY = 254.0, 195.0, 224.0, 94.0      # the logo's outline on the 512x400 screen
TILE_X, TILE_Y = 77, 37                         # the number grid repeats
DPI = {"mdpi": 1, "hdpi": 1.5, "xhdpi": 2, "xxhdpi": 3, "xxxhdpi": 4}


def capture(host, roms, work):
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    script = os.path.join(work, "script.txt")
    with open(script, "w") as f:
        f.write(SCRIPT)
    with open(os.path.join(work, "log.txt"), "w") as log:
        subprocess.run([host, roms, "--script", script, "--out", work, "--snap", str(FRAME),
                        "--frames", str(FRAME)], stderr=log, check=True)
    with open(os.path.join(work, "frame_%05d.ppm" % FRAME), "rb") as f:
        magic, size, _, px = f.read().split(b"\n", 3)
    if magic != b"P6" or size.split() != [b"512", b"400"]:
        raise ValueError("unexpected picture from " + host)
    # gold at the left and right ends of the outline: it's the right screen
    for x in (37, 470):
        r, g, b = px[(185 * 512 + x) * 3:][:3]
        if not (r > 110 and g > 80 and b < 130):
            raise ValueError("the logo isn't where it should be in frame %d" % FRAME)
    return px


def pixel(px, x, y):
    """The title screen at x, y; past its edges, the number grid again (from the rows above the logo)."""
    if not 0 <= x < W:
        x, y = x % TILE_X, y % (2 * TILE_Y)
    elif y < 0:
        y %= 2 * TILE_Y
    while y >= H:
        y -= TILE_Y
    o = (y * W + x) * 3
    return px[o:o + 3]


def draw(px, n, width, logo_only=False):
    """n x n RGBA, the logo `width` pixels wide in the middle; logo_only: transparent around it."""
    k = width / (2 * RX)
    s = max(2, math.ceil(2 / k)) if k < 1 else 2     # samples each way
    rows = []
    for y in range(n):
        row = bytearray([0])
        for x in range(n):
            sr = sg = sb = hit = 0
            for j in range(s):
                v = (y + (j + .5) / s - n / 2) / k
                for i in range(s):
                    u = (x + (i + .5) / s - n / 2) / k
                    e = math.sqrt((u / RX) ** 2 + (v / RY) ** 2)
                    if logo_only and e > 1:
                        continue
                    fx, fy = CX + u - .5, CY + v - .5
                    x0, y0 = math.floor(fx), math.floor(fy)
                    ax, ay = fx - x0, fy - y0
                    dim = min(1, max(.38, 1 - (e - 1) * .28))
                    for w, xx, yy in (((1 - ax) * (1 - ay), x0, y0), (ax * (1 - ay), x0 + 1, y0),
                                      ((1 - ax) * ay, x0, y0 + 1), (ax * ay, x0 + 1, y0 + 1)):
                        r, g, b = pixel(px, xx, yy)
                        sr += w * dim * r
                        sg += w * dim * g
                        sb += w * dim * b
                    hit += 1
            row += bytes([round(c / hit) for c in (sr, sg, sb)] + [round(hit / (s * s) * 255)]) if hit else b"\0\0\0\0"
        rows.append(bytes(row))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0)) \
        + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b"")


def make(host, roms, work, res):
    px = capture(host, roms, work)
    shutil.rmtree(res, ignore_errors=True)
    for name, k in DPI.items():
        d = os.path.join(res, "mipmap-" + name)
        os.makedirs(d)
        n, big = round(48 * k), round(108 * k)
        with open(os.path.join(d, "ic_launcher.png"), "wb") as f:
            f.write(draw(px, n, n * .95))
        # adaptive icon: launchers cut it to a circle or rounded square, 66 of 108 are always seen
        with open(os.path.join(d, "ic_launcher_logo.png"), "wb") as f:
            f.write(draw(px, big, big * 65 / 108, True))
        with open(os.path.join(d, "ic_launcher_back.png"), "wb") as f:
            f.write(draw(px, big, big * 65 / 108))
    os.makedirs(os.path.join(res, "mipmap-anydpi-v26"))
    with open(os.path.join(res, "mipmap-anydpi-v26", "ic_launcher.xml"), "w") as f:
        f.write('<?xml version="1.0" encoding="utf-8"?>\n<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
                '    <background android:drawable="@mipmap/ic_launcher_back" />\n    <foreground android:drawable="@mipmap/ic_launcher_logo" />\n</adaptive-icon>\n')
