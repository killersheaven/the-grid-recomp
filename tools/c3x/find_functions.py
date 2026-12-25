"""Recursive-descent function finder for TMS320C3x code (killersheaven).

Usage: python -I find_functions.py <maindata.bin> <out_dir> [--ram <runtime_ram.bin>]
           [--table <word_addr>:<count>:<stride>:<field>] [--entry <hex>]...

The RAM image is words 0x000000-0x03FFFF of maindata (what the boot code copies);
0x400000-0x43FFFF aliases it, 0xA00000+ is ROM. Entries: words 0x01-0x3F of the
vector table (and of a runtime RAM dump, which holds vectors the game installs),
the reset stub 0x29000, extra --entry addresses and handler fields of --table
records. Writes functions.txt, indirect.txt, code_map.bin (1 byte per RAM word:
0 unknown, 1 code, 2 delay slot / repeated) and summary.txt into out_dir
(game-derived output: keep it next to the ROMs).
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from flow import decode  # noqa: E402

RAM_WORDS = 0x40000

ap = argparse.ArgumentParser()
ap.add_argument("image")
ap.add_argument("out")
ap.add_argument("--ram")
ap.add_argument("--table", action="append", default=[])
ap.add_argument("--entry", action="append", default=[])
ap.add_argument("--code", default="29000-3E000,A40000-A50000",
                help="code ranges (hex lo-hi,lo-hi) that data words may point into for --pointers/--gaps")
ap.add_argument("--listing", action="append", default=[],
                help="c3xdasm listing of the RAM image: words MAME's disassembler can't decode "
                     "(blank or '??') are treated as not-code")
ap.add_argument("--inline", action="append", default=[],
                help="manual inline-argument rule <callee>:<kind>[:n]; kinds: fixed n (returns past n words), "
                     "zlist, maybe n (returns past n words or to the call site), noret (never returns to the call site), calltab n (calls one of n inline "
                     "entries, then returns past them)")
ap.add_argument("--gaps", action="store_true",
                help="with --pointers: also seed code that follows an unconditional return (heuristic)")
ap.add_argument("--pointers", action="store_true",
                help="also seed from data words that point into the code range (heuristic, iterated)")
a = ap.parse_args()

data = open(a.image, "rb").read()
rom = struct.unpack("<%dI" % (len(data) // 4), data)
ram = rom[:RAM_WORDS]
live = struct.unpack("<%dI" % RAM_WORDS, open(a.ram, "rb").read()) if a.ram else None


def read(addr):
    if addr < RAM_WORDS:
        return ram[addr]
    if 0x400000 <= addr < 0x400000 + RAM_WORDS:
        return ram[addr - 0x400000]
    if 0xA00000 <= addr < 0xA00000 + len(rom):
        return rom[addr - 0xA00000]
    return None


def canon(addr):
    return addr - 0x400000 if 0x400000 <= addr < 0x400000 + RAM_WORDS else addr


def cached(fn):
    """The image does not change, so what a word decodes to and whether a routine could
    start there does not either. Every pointer pass asks for the same ones again."""
    known = {}

    def ask(*args):
        try:
            return known[args]
        except KeyError:
            known[args] = v = fn(*args)
            return v
    return ask


decode = cached(decode)
entries = {}   # addr -> reason


BOOT_VECTOR = 0x14800   # MAME doubles the reset vector (*m_ram_base <<= 1): runs at 0x29000


def add_entry(addr, why):
    addr = canon(addr)
    if addr == BOOT_VECTOR:
        return
    if read(addr) is None:
        return
    entries.setdefault(addr, why)


add_entry(0x29000, "reset stub")
for v in range(1, 0x40):
    add_entry(ram[v], "vector %02X" % v)
    if live:
        add_entry(live[v], "runtime vector %02X" % v)
for e in a.entry:
    add_entry(int(e, 16), "extra")
for t in a.table:
    base, count, stride, field = (int(x, 0) for x in t.split(":"))
    for i in range(count):
        add_entry(ram[base + i * stride + field], "table %X[%d]" % (base, i))

import re


class Listing:
    """addr -> MAME disassembly text. A listing has a line for every word but only few are
    looked at, so a line is taken apart when it is asked for the first time."""
    LINE = re.compile(r"([0-9A-F]{6}): [0-9A-F]{8}  ?(.*)")

    def __init__(self, paths):
        self.known, self.bad, self.parts = {}, set(), []
        for path in paths:
            lines = open(path).read().split("\n")
            m, last = self.LINE.match(lines[0]), self.LINE.match(lines[-1] or lines[-2] if len(lines) > 1 else lines[0])
            start, count = (int(m.group(1), 16), len(lines) - (not lines[-1])) if m else (0, 0)
            if m and last and int(last.group(1), 16) == start + count - 1:
                self.parts.insert(0, (start, start + count, lines))     # a later listing goes over an earlier one
                continue
            for x in range(len(lines)):         # not one line a word: take all of it now
                m = self.LINE.match(lines[x])
                if m:
                    self.parts.insert(0, (int(m.group(1), 16), int(m.group(1), 16) + 1, [lines[x]]))

    def __bool__(self):
        return bool(self.parts)

    def get(self, addr, default=""):
        t = self.known.get(addr)
        if t is None:
            for lo, hi, lines in self.parts:
                if lo <= addr < hi:
                    m = self.LINE.match(lines[addr - lo])
                    if m and int(m.group(1), 16) == addr:
                        t = " ".join(m.group(2).split())
                        if not t or "??" in t:
                            self.bad.add(addr)
                        break
            else:
                return default
            if t is None:
                return default
            self.known[addr] = t
        return t


class Invalid:
    """The words the disassembler could not decode."""
    def __contains__(self, addr):
        text.get(addr)
        return addr in text.bad


text, invalid = Listing(a.listing), Invalid()


inline_kind = {}    # callee -> ("fixed", n) | ("zlist", 0) | ("jtab", n) | ("unknown", 0) | None


for rule in a.inline:
    parts = rule.split(":")
    inline_kind[int(parts[0], 16)] = (parts[1], int(parts[2], 0) if len(parts) > 2 else 0, 0)


def returns_push(pc):
    """'PUSH ARn' that is the return itself: in a BUD/BRD delay slot or right before RETSU."""
    if any(text.get(pc - k, "").startswith(("BUD ", "BRD ")) for k in (1, 2, 3)):
        return True
    for k in range(1, 9):                    # PUSH ARn ; [straight code, calls] ; RETSU
        t = text.get(pc + k, "")
        if t == "RETSU":
            return True
        if t.startswith(("POP", "PUSH", "B", "RETS")):
            return False
    return False


def classify_inline(t):
    """Callees that start with POP ARn take their arguments from the words after the
    CALL and return past them (BU ARn, or PUSH ARn; RETS). Count the post-increment
    reads through ARn (and copies of it) on the straight path to that return:
    a fixed count, or a loop that reads until a zero word."""
    if t in inline_kind:
        return inline_kind[t]
    inline_kind[t] = None
    mb = re.fullmatch(r"B(?:U|R) \$([0-9A-F]+)", text.get(t, ""))
    if mb and int(mb.group(1), 16) != t:     # a plain jump to the real helper (0xA4C95F -> 0xA4C961)
        inline_kind[t] = classify_inline(int(mb.group(1), 16))
        return inline_kind[t]
    m = re.fullmatch(r"POP (AR[0-7])", text.get(t, ""))
    start = t + 1
    if not m and not re.match(r"B(?:U|R)D ", text.get(t, "")):   # calls/plain ops first, then the POP (0x32A95)
        for k in range(1, 5):
            tk = text.get(t + k - 1, "")
            if tk.startswith(("POP", "PUSH", "RETS", "RETI", "TRAP")) or (tk.startswith("B") and not tk.startswith("BUD")):
                break
            m = re.fullmatch(r"POP (AR[0-7])", text.get(t + k, ""))
            if m:
                start = t + k + 1
                break
    if not m:                                # 'BUD $x' with the POP in a delay slot
        mb = re.fullmatch(r"B(?:U|R)D \$([0-9A-F]+)", text.get(t, ""))
        if not mb:
            return None
        for k in (1, 2, 3):
            m = re.fullmatch(r"POP (AR[0-7])", text.get(t + k, ""))
            if m:
                break
        if not m:
            return None
        start = int(mb.group(1), 16)
    regs, n, pc, saved, pushed_back, counts = {m.group(1)}, 0, start, {}, None, set()
    for _ in range(64):
        tx = text.get(pc, "")
        mnem, _, ops = tx.partition(" ")
        ops = ops.split(",")
        if mnem == "PUSH" and ops[0] in regs and not returns_push(pc):
            saved[ops[0]] = n                # pointer saved with n words consumed so far
            if pushed_back is None:
                pushed_back = n
            regs.discard(ops[0])             # the register is free for other uses until the POP
        if tx.startswith("RETS") and pushed_back is not None:
            # the pointer went back on the stack and a return (even a conditional one) uses it:
            # the routine comes back to the call site + pushed_back (0x35E5B, 0x2DCF3; the latter
            # also has a path that jumps into a reader of the following words: left dynamic)
            if not any(text.get(x, "").startswith("POP AR") and text.get(x, "")[4:] in saved for x in range(start, pc)):
                inline_kind[t] = ("fixed", pushed_back)
                return inline_kind[t]
        if mnem == "POP" and ops[0] in saved:
            regs.add(ops[0])                 # ...and restored: back to that count
            n = saved.pop(ops[0])
        if mnem == "ADDI" and len(ops) == 2 and ops[1] in regs and ops[0].startswith("$"):
            n += int(ops[0][1:], 16)         # skips K inline words
        if mnem == "ADDI" and len(ops) == 2 and ops[1] in regs and not ops[0].startswith("$"):
            # the return address is the base of a jump table: 'LDI *ARn,Rx ; BU Rx'
            nxt_tx = text.get(pc + 1, "")
            mm = re.fullmatch(r"LDI \*%s,(\S+)" % ops[1], nxt_tx)
            if mm and any(re.fullmatch(r"BU?D? %s" % mm.group(1), text.get(pc + j, "")) for j in (2, 3, 4)):
                bound = None
                for x in range(t + 1, pc):
                    mm = re.fullmatch(r"CMPI \$([0-9A-F]+),%s" % ops[0], text.get(x, ""))
                    if mm:
                        bound = int(mm.group(1), 16) + 1
                inline_kind[t] = ("jtab", bound or 0, n)
                return inline_kind[t]
        if mnem == "ADDI" and len(ops) == 2 and ops[1] in regs and ops[0] in counts:
            inline_kind[t] = ("counted", 0)  # first inline word = how many follow (0x3321A: random pick)
            return inline_kind[t]
        if any("*%s++(1)" % r in tx for r in regs):
            n += 1
            if n == 1 and mnem == "LDI" and len(ops) == 2:
                counts.add(ops[1])
        elif len(ops) == 2 and ops[1] in counts and mnem != "CMPI":
            counts.discard(ops[1])           # overwritten
        if mnem == "LDI" and len(ops) == 2 and ops[0] in regs:
            regs.add(ops[1])
        f = decode(read(pc), pc)
        if f.kind == "br" and f.target <= pc and any("*%s++(1)" % r in text.get(x, "")
                                                    for x in range(f.target, pc) for r in regs):
            inline_kind[t] = ("zlist", 0)
            return inline_kind[t]
        returns_here = (mnem in ("BU", "BUD") and ops[0] in regs) or (
            mnem == "PUSH" and ops[0] in regs and returns_push(pc))
        if returns_here:
            inline_kind[t] = ("fixed", n)
            return inline_kind[t]
        if f.kind in ("ret", "reti", "br_reg", "swi") and f.unconditional:
            break
        if f.kind == "call" and canon(f.target) != t:
            sub = classify_inline(canon(f.target))      # skip a nested call's own inline words
            if sub and sub[0] == "fixed":
                pc += 1 + sub[1]
                continue
            if sub and sub[0] == "counted":
                pc += 2 + (read(pc + 1) or 0)
                continue
            if sub and sub[0] == "zlist":
                pc += 1
                while read(pc) not in (0, None):
                    pc += 1
                pc += 1
                continue
        pc = f.target if (f.kind == "br" and f.unconditional and not f.delayed) else pc + 1
    inline_kind[t] = ("unknown", 0)
    return inline_kind[t]


inline_sites = []   # (site, callee, kind, words skipped)
slot_words = set()  # delay-slot words (RAM and ROM)
rom_data = set()    # inline argument words in ROM
tables = {}         # br_reg site -> (table base, entries, how the bound was found)


pop_returns = set()  # 'POP Rn ... B Rn': return through an address taken off the stack
frame_returns = set()   # TI C epilogue: 'LDI *-AR3(1),Rn ; LDI *AR3,AR3 ; ... ; BU Rn'
inline_returns = set()  # return through the advanced inline-argument pointer of the routine
bk_returns = set()      # 'B BK': BK holds the return address in this game's hand-written code


def dp_at(site):
    """DP for direct addresses at site: the nearest 'LDI(U) $xx,DP' before it in the same
    straight line, else the convention (RAM code 0, ROM C code 0xA4)."""
    for k in range(1, 200):
        t = text.get(site - k, "")
        m = re.fullmatch(r"LDIU? \$([0-9A-F]+),DP", t)
        if m:
            return int(m.group(1), 16)
        if t.startswith(("RETS", "BR ", "BU ", "BUD ")):
            break
    return 0xA4 if site >= 0xA00000 else 0


def classify_return(site, fn):
    """Register branches that are returns in disguise."""
    t = text.get(site, "").split()
    if len(t) < 2:
        return None
    reg = t[-1]
    if reg == "BK":
        return "bk"
    for k in range(1, 9):
        u = text.get(site - k, "")
        if u == "LDI *-AR3(1),%s" % reg:
            return "frame"
    ik = inline_kind.get(fn)
    if ik and ik[0] in ("fixed", "zlist", "counted") and reg.startswith("AR"):
        return "inline"
    return None


def popped_return(site):
    t = text.get(site, "").split()
    if not t:
        return False
    reg = t[-1]
    for k in range(1, 9):
        t = text.get(site - k, "")
        mnem, _, ops = t.partition(" ")
        if mnem == "POP" and ops == reg:
            return True
        if ops.split(",")[-1] == reg and not mnem.startswith(("CMP", "TST", "STI", "STF", "PUSH", "B")):
            return False        # redefined by something else first
        if mnem in ("RETSU", "BR", "CALL") or (mnem.startswith("B") and k > 3):
            return False
    return False


def resolve_table(site):
    """Switch tables. Scan back (straight line, up to 16 words) from 'B[U][D] Rt' for
        LDI (@pool),ARb ; [ADDI Ri,ARb] ; LDI *ARb,Rt   or   LDI *+ARb(IRn|Ri),Rt
    where @pool is a constant-pool word holding the table address. The entry count
    comes from a 'CMPI $N,Ri' followed by BHI/BGT (N+1) or BHS/BGE (N) before the
    load; without one, entries are read while they point into the code range."""
    tx = text.get(site, "")
    m = re.fullmatch(r"BU?D? (\S+)", tx) or re.fullmatch(r"B(?:U|)D? (\S+)", tx)
    if not m:
        return None
    want = m.group(1)
    base_reg = index_reg = None
    base = None
    for k in range(1, 17):
        t = text.get(site - k, "")
        mnem, _, ops = t.partition(" ")
        ops = ops.split(",")
        if base_reg is None:
            if mnem == "LDI" and len(ops) == 2 and ops[1] == want:
                mm = re.fullmatch(r"\*(?:\+)?(AR[0-7])(?:\((IR[01]|R\d+|AR[0-7])\))?", ops[0])
                if mm:
                    base_reg, index_reg = mm.group(1), mm.group(2)
                    continue
                if ops[0] in ("R%d" % i for i in range(12)) or ops[0].startswith("AR"):
                    want = ops[0]        # moved through another register
                    continue
                return None
            continue
        if mnem == "ADDI" and len(ops) == 2 and ops[1] == base_reg:
            index_reg = ops[0]
            continue
        if mnem == "LDI" and len(ops) == 2 and ops[1] == base_reg:
            mm = re.fullmatch(r"\(\$?([0-9A-F]+)\)", ops[0])
            if not mm:
                return None
            pool = (dp_at(site) << 16) | int(mm.group(1), 16)
            if read(pool) is None:
                return None
            base = canon(read(pool))
            first_load = site - k
            break
    if base is None or read(base) is None:
        return None
    count, how = None, "scan"
    for k in range(1, 24):
        t = text.get(first_load - k, "")
        mnem, _, ops = t.partition(" ")
        ops = ops.split(",")
        if mnem == "CMPI" and len(ops) == 2 and ops[0].startswith("$") and (index_reg is None or ops[1] == index_reg):
            n = int(ops[0][1:], 16)
            for j in range(1, 4):           # the bounds branch (or clamp) follows the compare
                b = text.get(first_load - k + j, "")
                mc = re.fullmatch(r"LDIHI \$([0-9A-F]+),\S+", b)
                if mc:                      # CMPI $N,IR0 ; LDIHI $M,IR0: entries 0..M (TI C switch)
                    count, how = int(mc.group(1), 16) + 1, "CMPI/LDIHI"
                    break
                if re.match(r"BHI|BGT", b):
                    count, how = n + 1, "CMPI/%s" % b.split()[0]
                elif re.match(r"BHS|BGE", b):
                    count, how = n, "CMPI/%s" % b.split()[0]
            break
        if mnem in ("RETSU", "BU", "BR", "CALL"):
            break
    targets = []
    for i in range(count if count is not None else 512):
        v = read(base + i)
        if v is None:
            break
        v = canon(v)
        if not (in_code(v) and v not in invalid):
            if count is not None:
                how += " (cut at %d)" % i    # compare allows more entries than the table holds
            break
        targets.append(v)
    if not targets:
        return None
    tables[site] = (base, len(targets), how)
    return targets
bad_hits = []       # (pc, function) where a trusted walk met an undecodable word
CODE_RANGES = [tuple(int(x, 16) for x in r.split("-")) for r in a.code.split(",")]


def in_code(v):
    return any(lo <= v < hi for lo, hi in CODE_RANGES)


def is_code_word(x):
    """Instruction or delay slot already found (RAM via code_map, ROM via owner)."""
    if x < RAM_WORDS:
        return code_map[x] in (1, 2)
    return x in owner


def is_known(x):
    """Found as an instruction, a delay slot or inline data."""
    return code_map[x] != 0 if x < RAM_WORDS else x in owner or x in rom_data
owner = {}          # instruction addr -> function entry
code_map = bytearray(RAM_WORDS)
functions = {}      # entry -> dict
indirect = []       # (site, kind, reg, function)
outside = []        # (site, target, kind)
queue = list(entries)
done = set()


reject_why = {}


@cached
def plausible(t, limit=4000):
    """Filter for pointer seeds (data that only looks like a pointer): walk the would-be
    function (branches, not calls) and reject it if it leaves mapped memory, runs into
    an undecodable word, an all-ones word or three zero words, or (with --ram) touches a word that differs in the runtime
    dump, since code is not rewritten after boot outside the boot stub."""
    seen, work = set(), [t]
    while work:
        pc = work.pop()
        while pc not in seen:
            if len(seen) > limit:
                reject_why[t] = ('limit', pc)
                return False                 # no real routine here is that long; data that decodes
            op = read(pc)
            if op is None or op == 0xFFFFFFFF or pc in invalid:
                reject_why[t] = ('bad word', pc)
                return False
            if op == 0 and read(pc + 1) == 0 and read(pc + 2) == 0:
                reject_why[t] = ('zero run', pc)
                return False                 # 0 is ABSF R0,R0 and does occur in code; a run of them is data
            if live and pc < RAM_WORDS and live[pc] != op:
                reject_why[t] = ('changed at run time', pc)
                return False
            seen.add(pc)
            f = decode(op, pc)
            if f.kind in ("br", "call") and read(canon(f.target)) is None:
                reject_why[t] = ('target outside', pc)
                return False
            if f.kind == "call" and text:
                ik = classify_inline(canon(f.target))
                if ik and ik[0] in ("noret", "jtab"):
                    break                            # control does not come back to pc + 1
                if ik and ik[0] in ("fixed", "calltab"):
                    pc += 1 + ik[1]
                    continue
                if ik and ik[0] == "counted":
                    pc += 2 + (read(pc + 1) or 0)
                    continue
                if ik and ik[0] == "zlist":
                    pc += 1
                    while read(pc) not in (0, None):
                        pc += 1
                    pc += 1
                    continue
            if f.kind == "br":
                work.append(canon(f.target))
            if f.kind in ("br", "br_reg", "ret", "reti", "swi") and f.unconditional:
                if f.delayed:
                    seen.update((pc + 1, pc + 2, pc + 3))
                break
            pc += 4 if f.delayed else 1
    return True


def gap_seeds():
    """Code right after an unconditional return or branch (or its delay slots) that nothing
    found points to: hand-written routines placed back to back. Same checks as pointer seeds."""
    new = []
    for lo, hi in CODE_RANGES:
        for pc in range(lo + 1, hi):
            if read(pc) is None or is_known(pc) or not is_code_word(pc - 1) or pc in done:
                continue
            prev = pc - 1
            while prev > lo and prev in slot_words:          # step back over delay slots
                prev -= 1
            f = decode(read(prev), prev)
            if not (f.unconditional and f.kind in ("br", "br_reg", "ret", "reti")):
                continue
            if f.delayed and prev + 4 != pc:
                continue
            if not plausible(pc):
                continue
            entries.setdefault(pc, "gap after %06X" % prev)
            new.append(pc)
    return new


pointer_words = []      # (addr, target) of every word that reads as a pointer into the code ranges


def pointer_seeds():
    new = []
    if not pointer_words:
        for pc in list(range(RAM_WORDS)) + [x for lo, hi in CODE_RANGES if lo >= RAM_WORDS for x in range(lo, hi)]:
            v = read(pc)
            if v is not None and in_code(canon(v)):
                pointer_words.append((pc, canon(v)))
    for pc, v in pointer_words:
        # Words marked as code can still be a pointer table that an earlier seed ran into
        # (A4C936-A4C95E, the button handlers). A pointer reads as ABSF of an unused
        # addressing form or ABSI, so scan those too, but not delay slots of real branches.
        if pc in slot_words and is_code_word(pc):
            continue
        if v not in owner and v not in done and plausible(v):
            entries.setdefault(v, "pointer@%06X" % pc)
            new.append(v)
    return new


while True:
  while queue:
      fn = queue.pop()
      if fn in done:
          continue
      done.add(fn)
      info = {"why": entries.get(fn, "call"), "insns": 0, "calls": set(), "lo": fn, "hi": fn,
              "shared": 0}
      functions[fn] = info
      work = [fn]
      seen = set()
      while work:
          pc = work.pop()
          while True:
              if pc in seen:
                  break
              op = read(pc)
              if op is None:
                  outside.append((pc, None, "ran off mapped memory"))
                  break
              if pc in invalid:
                  bad_hits.append((pc, fn))
              seen.add(pc)
              if pc in owner and owner[pc] != fn:
                  info["shared"] += 1
              owner.setdefault(pc, fn)
              if pc < RAM_WORDS:
                  code_map[pc] = code_map[pc] or 1
              info["insns"] += 1
              info["lo"], info["hi"] = min(info["lo"], pc), max(info["hi"], pc)
              f = decode(op, pc)
              nxt = pc + 1
              if f.delayed:
                  for k in range(1, 4):           # delay slots run before the branch
                      s = pc + k
                      if read(s) is not None:
                          seen.add(s)
                          owner.setdefault(s, fn)
                          slot_words.add(s)
                          if s < RAM_WORDS:
                              code_map[s] = 2
                          info["insns"] += 1
                          info["hi"] = max(info["hi"], s)
                  nxt = pc + 4
              if f.kind == "call":
                  t = canon(f.target)
                  if read(t) is None:
                      outside.append((pc, f.target, "call"))
                  else:
                      info["calls"].add(t)
                      if t not in done:
                          entries.setdefault(t, "call")
                          queue.append(t)
                      ik = classify_inline(t) if text else None
                      if ik and ik[0] == "unknown":
                          inline_sites.append((pc, t, "unknown", -1))   # ordinary call; review
                      if ik and ik[0] == "maybe":     # usually returns past n words, sometimes right here
                          inline_sites.append((pc, t, "fixed", ik[1]))
                          work.append(nxt + ik[1])
                      if ik and ik[0] == "noret":
                          inline_sites.append((pc, t, "noret", 0))
                          break
                      if ik and ik[0] == "calltab":
                          for k in range(ik[1]):
                              v = canon(read(nxt + k))
                              if nxt + k < RAM_WORDS:
                                  code_map[nxt + k] = 3
                              else:
                                  rom_data.add(nxt + k)
                              if read(v) is not None:
                                  info["calls"].add(v)
                                  if v not in done:
                                      entries.setdefault(v, "call table @%06X" % pc)
                                      queue.append(v)
                          inline_sites.append((pc, t, "calltab", ik[1]))
                          if not f.unconditional:
                              break
                          pc = nxt + ik[1]
                          continue
                      if ik and ik[0] == "jtab":
                          n, first = ik[1], nxt + ik[2]   # header words come before the table
                          for k in range(nxt, first):
                              if k < RAM_WORDS:
                                  code_map[k] = 3
                              else:
                                  rom_data.add(k)
                          if not n and ik[2] == 1 and 0 < (read(nxt) or 0) <= 64:
                              n = read(nxt)               # one header word holding the count (0x32D0A: random pick of n)
                          if not n:                       # no clamp found: read while they point into code
                              while in_code(canon(read(first + n) or 0)) and first + n not in owner:
                                  n += 1
                          for k in range(n):
                              v = canon(read(first + k))
                              if first + k < RAM_WORDS:
                                  code_map[first + k] = 3
                              else:
                                  rom_data.add(first + k)
                              if read(v) is not None:
                                  if v < RAM_WORDS:
                                      owner.setdefault(v, fn)
                                  work.append(v)
                          inline_sites.append((pc, t, "jtab", n))
                          tables[pc] = (first, n, "inline jump table via %06X" % t)
                          break
                      if ik and ik[0] in ("fixed", "zlist", "counted"):
                          if ik[0] == "fixed":
                              skip = ik[1]
                          elif ik[0] == "counted":
                              skip = 1 + (read(nxt) or 0)
                          elif ik[0] == "zlist":
                              skip = 0
                              while read(nxt + skip) not in (0, None):
                                  skip += 1
                              skip += 1
                          inline_sites.append((pc, t, ik[0], skip))
                          for k in range(skip):
                              if nxt + k < RAM_WORDS:
                                  code_map[nxt + k] = 3       # inline argument data
                              else:
                                  rom_data.add(nxt + k)
                          if not f.unconditional:
                              break                           # conditional inline call: unclear, stop
                          pc = nxt + skip
                          continue
              elif f.kind in ("call_reg",):
                  indirect.append((pc, "call", f.reg, fn))
              elif f.kind == "br":
                  t = canon(f.target)
                  if read(t) is None:
                      outside.append((pc, f.target, "branch"))
                  elif t in entries and t != fn:
                      info["calls"].add(t)        # tail call into another function
                  else:
                      work.append(t)
                  if f.unconditional:
                      break
              elif f.kind == "br_reg":
                  tt = resolve_table(pc) if text and f.unconditional else None
                  cr = classify_return(pc, fn) if text and not tt else None
                  if text and not tt and popped_return(pc):
                      pop_returns.add(pc)
                      if f.unconditional:
                          break
                  elif cr:
                      {"frame": frame_returns, "inline": inline_returns, "bk": bk_returns}[cr].add(pc)
                      if f.unconditional:
                          break
                  elif tt:
                      for v in tt:
                          if v < RAM_WORDS:
                              owner.setdefault(v, fn)     # case labels belong to this function
                          work.append(v)
                  else:
                      indirect.append((pc, "branch", f.reg, fn))
                  if f.unconditional:
                      break
              elif f.kind in ("ret", "reti"):
                  if f.unconditional:
                      break
              elif f.kind == "swi":
                  break
              pc = nxt

  if not a.pointers:
      break
  queue = pointer_seeds()
  if queue:
      print("pointer pass: %d new seeds" % len(queue))
      continue
  if a.gaps:
      queue = gap_seeds()
      if queue:
          print("gap pass: %d new seeds" % len(queue))
          continue
  break

os.makedirs(a.out, exist_ok=True)
with open(os.path.join(a.out, "functions.txt"), "w") as fh:
    fh.write("# entry lo hi insns ncalls shared why\n")
    for fn in sorted(functions):
        i = functions[fn]
        fh.write("%06X %06X %06X %5d %4d %4d %s\n" % (fn, i["lo"], i["hi"], i["insns"], len(i["calls"]),
                                                      i["shared"], i["why"]))
with open(os.path.join(a.out, "indirect.txt"), "w") as fh:
    fh.write("# site kind reg function\n")
    for site, kind, reg, fn in sorted(indirect):
        fh.write("%06X %s R%d %06X\n" % (site, kind, reg, fn))
with open(os.path.join(a.out, "switch_tables.txt"), "w") as fh:
    fh.write("# site table entries bound\n")
    for site in sorted(tables):
        b, n, how = tables[site]
        fh.write("%06X %06X %d %s\n" % (site, b, n, how))
with open(os.path.join(a.out, "inline_calls.txt"), "w") as fh:
    fh.write("# site callee kind words_skipped\n")
    for site, t, kind, skip in sorted(set(inline_sites)):
        fh.write("%06X %06X %s %d\n" % (site, t, kind, skip))
ROM_CODE_LO, ROM_CODE_HI = 0xA40000, 0xA50000        # code that runs from ROM (not copied to RAM)
rom_map = bytearray(ROM_CODE_HI - ROM_CODE_LO)
for x in owner:
    if ROM_CODE_LO <= x < ROM_CODE_HI:
        rom_map[x - ROM_CODE_LO] = 1
open(os.path.join(a.out, "rom_code_map_a40000.bin"), "wb").write(bytes(rom_map))
open(os.path.join(a.out, "code_map.bin"), "wb").write(bytes(code_map))
code_words = sum(1 for b in code_map if b in (1, 2))
summary = [
    "entries seeded: %d (pointer seeds %d, gap seeds %d)" % (
        sum(1 for w in entries.values() if w != "call"),
        sum(1 for w in entries.values() if w.startswith("pointer")),
        sum(1 for w in entries.values() if w.startswith("gap"))),
    "functions: %d" % len(functions),
    "code words in RAM image: %d (%.1f%%)" % (code_words, 100.0 * code_words / RAM_WORDS),
    "indirect sites left (unique): %d (calls %d, branches %d; RAM %d, ROM %d)" % (
        len({x[0] for x in indirect}), len({x[0] for x in indirect if x[1] == "call"}),
        len({x[0] for x in indirect if x[1] == "branch"}), len({x[0] for x in indirect if x[0] < RAM_WORDS}),
        len({x[0] for x in indirect if x[0] >= RAM_WORDS})),
    "returns through a popped address: %d; C frame returns: %d; through the inline pointer: %d; through BK: %d"
    % (len(pop_returns), len(frame_returns), len(inline_returns), len(bk_returns)),
    "functions in ROM (run from 0xA40000+, not copied to RAM): %d" % sum(1 for f in functions if f >= 0xA00000),
    "targets outside mapped memory: %d" % len(outside),
    "switch tables resolved: %d (%d bounded by a compare)" % (len(tables), sum(1 for t in tables.values() if t[2] != "scan")),
    "inline-argument callees: %s" % ", ".join("%06X:%s%s" % (t, k[0], "/%d" % k[1] if k[0] in ("fixed", "jtab", "calltab") else "")
                                             for t, k in sorted(inline_kind.items()) if k),
    "  (kinds: fixed/n, zlist, jtab/n, calltab/n, noret, unknown = treated as an ordinary call)",
    "inline-argument call sites: %d" % len(set(inline_sites)),
    "undecodable words reached: %d %s" % (len(bad_hits), " ".join("%06X(in %06X)" % b for b in bad_hits[:10])),
]
if live:
    changed = [i for i in range(RAM_WORDS) if code_map[i] in (1, 2) and ram[i] != live[i]]
    summary.append("code words changed at run time: %d %s" % (len(changed), " ".join("%06X" % c for c in changed[:20])))
open(os.path.join(a.out, "summary.txt"), "w").write("\n".join(summary) + "\n")
print("\n".join(summary))
for o in outside[:10]:
    print("outside:", "%06X" % o[0], o[1] and "%06X" % o[1], o[2])
