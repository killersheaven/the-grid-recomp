"""Build working images from a Zeus 2 ROM set the way MAME's ROM_LOAD32_WORD does.
Usage: python -I build_images.py <set_dir> <out_dir> <prog_prefix>
Writes maindata.bin (32-bit LE words, CPU 0xA00000+) and bankeddata.bin.
Output is game-derived: keep it next to the game files, never in a repo."""
import sys, os
def interleave(lo, hi):
    a, b = open(lo, 'rb').read(), open(hi, 'rb').read()
    assert len(a) == len(b)
    out = bytearray(len(a) * 2)
    for i in range(0, len(a), 2):
        out[i*2:i*2+2] = a[i:i+2]; out[i*2+2:i*2+4] = b[i:i+2]
    return bytes(out)
d, o, p = sys.argv[1:4]
os.makedirs(o, exist_ok=True)
main = interleave(f'{d}/{p}.u10', f'{d}/{p}.u11') + interleave(f'{d}/{p}.u12', f'{d}/{p}.u13')
open(f'{o}/maindata.bin', 'wb').write(main)
bank = b''.join(interleave(f'{d}/the_grid.u{x}', f'{d}/the_grid.u{x+1}') for x in (18, 20, 22))
open(f'{o}/bankeddata.bin', 'wb').write(bank)
print(len(main), len(bank))
