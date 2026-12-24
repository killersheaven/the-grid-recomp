"""Cross-check flow.py against MAME's disassembler text (c3xdasm output).
Usage: python -I check_flow.py <image.bin> <c3xdasm_listing.dis> [count]
Every word: our kind/target must agree with the mnemonic and target MAME printed."""
import re
import struct
import sys
import os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from flow import decode  # noqa: E402

img, lst = sys.argv[1], sys.argv[2]
count = int(sys.argv[3], 0) if len(sys.argv) > 3 else 0x40000
data = open(img, "rb").read()
words = struct.unpack_from("<%dI" % count, data)

line_re = re.compile(r"^([0-9A-F]{6}): ([0-9A-F]{8})  ?(\S*)\s*(.*)$")


def expect(mn, args):
    """Map MAME's text to (kind, target or None)."""
    tgt = None
    m = re.search(r"\$([0-9A-F]{6})", args)
    if m:
        tgt = int(m.group(1), 16)
    if mn in ("BR", "BRD"):
        return "br", tgt
    if mn == "CALL":
        return "call", tgt
    if mn == "RPTB":
        return "rptb", tgt
    if mn == "RPTS":
        return "rpts", None
    if mn == "SWI":
        return "swi", None
    if mn.startswith("RETI"):
        return "reti", None
    if mn.startswith("RETS"):
        return "ret", None
    if mn.startswith("TRAP"):
        return "trap", None
    if mn.startswith("IDLE"):
        return "idle", None
    if mn.startswith("CALL"):
        return ("call", tgt) if tgt is not None else ("call_reg", None)
    if mn.startswith("DB") or (mn.startswith("B") and mn not in ("BRD",)):
        return ("br", tgt) if tgt is not None else ("br_reg", None)
    return "seq", None


bad = 0
counts = {}
with open(lst) as fh:
    for line in fh:
        m = line_re.match(line.rstrip("\n"))
        if not m:
            continue
        pc = int(m.group(1), 16)
        if pc >= count:
            break
        mn, args = m.group(3), m.group(4)
        if "$" in mn:                      # 6-char mnemonics run into their operand
            mn, rest = mn.split("$", 1)
            args = "$" + rest + " " + args
        elif "," in mn and mn.startswith("DB"):
            mn, rest = mn.split("AR", 1) if "AR" in mn else (mn, "")
            args = "AR" + rest + " " + args
        if "||" in args or mn == "":
            mn_kind = ("seq", None)
        else:
            mn_kind = expect(mn, args)
        f = decode(words[pc], pc)
        ours = (f.kind, f.target if f.kind in ("br", "call", "rptb") else None)
        counts[f.kind] = counts.get(f.kind, 0) + 1
        if ours != mn_kind:
            bad += 1
            if bad <= 20:
                print("MISMATCH %06X %08X ours=%s mame=%s  | %s %s" % (pc, words[pc], ours, mn_kind, mn, args))
print("words checked:", count, "mismatches:", bad)
print("kinds:", dict(sorted(counts.items())))
