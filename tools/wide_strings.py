"""Find strings stored one char per 16-bit or 32-bit LE unit. Usage: python -I wide_strings.py <image> <unit 2|4> [minlen]"""
import sys, struct
data = open(sys.argv[1], 'rb').read(); u = int(sys.argv[2]); m = int(sys.argv[3]) if len(sys.argv) > 3 else 6
fmt = '<H' if u == 2 else '<I'
run, start = [], 0
for off in range(0, len(data) - u + 1, u):
    v = struct.unpack_from(fmt, data, off)[0]
    if 0x20 <= v < 0x7f:
        if not run: start = off
        run.append(chr(v))
    else:
        if len(run) >= m and sum(c.isalpha() for c in run) >= m * 0.6:
            print(f'{start:8x} {"".join(run)}')
        run = []
