"""Check decode.py word for word against MAME's disassembler (c3xdasm output).
usage: python -I check_decode.py <image.bin> <listing.dis> [<image base hex> <first pc hex> <count>]
Defaults: base 0, first pc 0, every line in the listing. Prints mismatches and a summary."""
import os
import struct
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from decode import decode, mame_text  # noqa: E402

img, lst = sys.argv[1], sys.argv[2]
base = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0
data = open(img, "rb").read()
nwords = len(data) // 4
words = struct.unpack_from("<%dI" % nwords, data)

bad = checked = 0
forms = {}
with open(lst, newline="") as fh:
    for line in fh:
        line = line.rstrip("\r\n")
        if len(line) < 18 or line[6] != ":":
            continue
        pc = int(line[:6], 16)
        word = int(line[8:16], 16)
        text = line[18:]
        idx = pc - base
        if not 0 <= idx < nwords or words[idx] != word:
            print("listing/image disagree at %06X" % pc)
            bad += 1
            continue
        ins = decode(word, pc)
        ours = mame_text(ins)
        forms[ins.form] = forms.get(ins.form, 0) + 1
        checked += 1
        if ours != text:
            bad += 1
            if bad <= 25:
                print("MISMATCH %06X %08X\n  ours: %r\n  mame: %r" % (pc, word, ours, text))
print("words checked:", checked, "mismatches:", bad)
print("forms:", dict(sorted(forms.items())))
sys.exit(1 if bad else 0)
