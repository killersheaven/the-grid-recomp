"""Compare MAME coverage (zeus2_coverage.lua) with the function finder's code map (killersheaven).

Usage: python -I compare_coverage.py <maindata.bin> <coverage_dir> <functions_dir> [--listing <dis>]...

The coverage is opcode fetches (reads at PC), so a fetched word the finder did not mark
as code is code it missed. Also reports how much of the finder's code this run executed.
"""
import argparse
import os
import re
import struct

ap = argparse.ArgumentParser()
ap.add_argument("image")
ap.add_argument("cov")
ap.add_argument("functions")
ap.add_argument("--listing", action="append", default=[])
a = ap.parse_args()

data = open(a.image, "rb").read()
rom = struct.unpack("<%dI" % (len(data) // 4), data)
RAM_WORDS = 0x40000


def read(addr):
    if addr < RAM_WORDS:
        return rom[addr]
    if 0xA00000 <= addr < 0xA00000 + len(rom):
        return rom[addr - 0xA00000]
    return None


text, invalid = {}, set()
for listing in a.listing:
    for line in open(listing):
        m = re.match(r"([0-9A-F]{6}): [0-9A-F]{8}  ?(.*)", line.rstrip("\n"))
        if m:
            text[int(m.group(1), 16)] = " ".join(m.group(2).split())
            if not m.group(2).strip() or "??" in m.group(2):
                invalid.add(int(m.group(1), 16))

code_map = open(os.path.join(a.functions, "code_map.bin"), "rb").read()

ranges = []
for line in open(os.path.join(a.cov, "coverage.txt")):
    m = re.match(r"([0-9A-F]{6})-([0-9A-F]{6}) (\d+)", line)
    if m:
        ranges.append((int(m.group(1), 16), int(m.group(2), 16)))
cov = open(os.path.join(a.cov, "coverage.bin"), "rb").read()
seen = []
pos = 0
for lo, hi in ranges:
    seen += [lo + i for i in range(hi - lo + 1) if cov[pos + i]]
    pos += hi - lo + 1

rom_map = open(os.path.join(a.functions, "rom_code_map_a40000.bin"), "rb").read()


def is_code(x):
    if x < RAM_WORDS:
        return code_map[x] != 0
    if 0xA40000 <= x < 0xA40000 + len(rom_map):
        return rom_map[x - 0xA40000] != 0
    return False


seen_set = set(seen)
print("fetched words: %d (RAM %d, ROM %d)" % (len(seen), sum(1 for x in seen if x < RAM_WORDS),
                                              sum(1 for x in seen if x >= RAM_WORDS)))
missed = [x for x in seen if not is_code(x)]
print("fetched but not found by the finder: %d" % len(missed))
for area, lo, hi, m in (("RAM", 0, RAM_WORDS, code_map), ("ROM", 0xA40000, 0xA40000 + len(rom_map), rom_map)):
    found = sum(1 for i in range(len(m)) if m[i] in (1, 2))
    run = sum(1 for i in range(len(m)) if m[i] in (1, 2) and lo + i in seen_set)
    print("%s: finder code words %d, fetched in this run %d (%.1f%%)" % (area, found, run, 100.0 * run / max(found, 1)))

# group missed fetches into runs and show where they start
runs, cur = [], []
for x in missed:
    if cur and x != cur[-1] + 1:
        runs.append(cur)
        cur = []
    cur.append(x)
if cur:
    runs.append(cur)
print("missed runs: %d" % len(runs))
for r in runs[:60]:
    print("  %06X-%06X (%d)  %s" % (r[0], r[-1], len(r), text.get(r[0], "")))
out = os.path.join(a.cov, "missed_code.txt")
with open(out, "w") as fh:
    for r in runs:
        fh.write("%06X %06X\n" % (r[0], r[-1]))
print("written", out)
