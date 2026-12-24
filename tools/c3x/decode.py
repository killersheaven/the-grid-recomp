"""TMS320C3x full instruction decoder (killersheaven).

decode(op, pc) turns one 32-bit word into an Insn: a mnemonic, a form, typed
operands and (for parallel instructions) a second Insn. The lifter works from
these fields. mame_text(insn) prints the same text as MAME's disassembler, so
check_decode.py can compare every word of an image with c3xdasm output.

Bit fields and the instruction table follow MAME's tms320c3x_dasm.cpp
(BSD-3-Clause, Aaron Giles); operand meaning follows TI's TMS320C3x User's
Guide (SPRU031) and MAME's core (indirect displacements are unsigned 8-bit).
"""
from dataclasses import dataclass, field
from typing import List, Optional, Tuple
import struct

REGNAME = ["R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7",
           "AR0", "AR1", "AR2", "AR3", "AR4", "AR5", "AR6", "AR7",
           "DP", "IR0", "IR1", "BK", "SP", "ST", "IE", "IF",
           "IOF", "RS", "RE", "RC", "??", "??", "??", "??"]
COND = ["U", "LO", "LS", "HI", "HS", "EQ", "NE", "LT", "LE", "GT", "GE", "??",
        "NV", "V", "NUF", "UF", "NLV", "LV", "NLUF", "LUF", "ZUF"] + ["??"] * 11


# ---- operands -------------------------------------------------------------
@dataclass(frozen=True)
class Reg:
    n: int


@dataclass(frozen=True)
class Direct:          # address = (DP & 0xFF) << 16 | off
    off: int


@dataclass(frozen=True)
class Ind:             # indirect: mode 0-31 (MAME's numbering), ARn, displacement (0-255)
    mode: int
    ar: int
    disp: int

    @property
    def is_reg(self):  # modes 28-31 in 3-operand / parallel forms name a register
        return self.mode >= 28

    @property
    def valid(self):
        return self.mode <= 25 or self.mode >= 28


@dataclass(frozen=True)
class Imm:             # 16-bit immediate; kind 'i' signed, 'u' unsigned, 'f' short float
    raw: int
    kind: str

    @property
    def value(self):
        if self.kind == "i":
            return self.raw - 0x10000 if self.raw & 0x8000 else self.raw
        return self.raw


@dataclass(frozen=True)
class Addr:            # absolute code address (branch/call/RPTB target)
    a: int


@dataclass(frozen=True)
class Trapn:
    n: int


Operand = object


@dataclass
class Insn:
    pc: int
    op: int
    mn: str                    # base mnemonic, e.g. "ADDI", "ADDI3", "LDI" (cond in .cond), "B", "DB"
    form: str                  # general, 3op, cond_load, branch, ..., par (see decode)
    ops: List[Operand] = field(default_factory=list)   # sources first, destination last
    dst: Optional[int] = None  # destination register number, if any
    cond: Optional[int] = None
    delayed: bool = False
    fp: bool = False           # floating-point instruction
    par: Optional["Insn"] = None   # second half of a parallel instruction
    valid: bool = True


# ---- field helpers ---------------------------------------------------------
def _ind(byte, disp):
    byte &= 0xFF
    return Ind((byte >> 3) & 31, byte & 7, disp)


def _sext16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


# flags as in MAME's table
FLOAT, INTEGER, UNSIGNED, NODEST, NOSOURCE, SWAPSRCDST = 1, 2, 4, 8, 16, 32
NOSOURCE1, NOSOURCE2 = 64, 128

GENERAL = {
    0x000: ("ABSF", FLOAT), 0x001: ("ABSI", INTEGER), 0x002: ("ADDC", INTEGER),
    0x003: ("ADDF", FLOAT), 0x004: ("ADDI", INTEGER), 0x005: ("AND", INTEGER | UNSIGNED),
    0x006: ("ANDN", INTEGER | UNSIGNED), 0x007: ("ASH", INTEGER),
    0x008: ("CMPF", FLOAT), 0x009: ("CMPI", INTEGER), 0x00A: ("FIX", FLOAT),
    0x00B: ("FLOAT", INTEGER), 0x00C: ("IDLE", NOSOURCE | NODEST), 0x00D: ("LDE", FLOAT),
    0x00E: ("LDF", FLOAT), 0x00F: ("LDFI", FLOAT),
    0x010: ("LDI", INTEGER), 0x011: ("LDII", INTEGER), 0x012: ("LDM", FLOAT),
    0x013: ("LSH", INTEGER), 0x014: ("MPYF", FLOAT), 0x015: ("MPYI", INTEGER),
    0x016: ("NEGB", INTEGER), 0x017: ("NEGF", FLOAT),
    0x018: ("NEGI", INTEGER), 0x019: ("NOP", NODEST), 0x01A: ("NORM", FLOAT),
    0x01B: ("NOT", INTEGER), 0x01C: ("POP", NOSOURCE), 0x01D: ("POPF", NOSOURCE),
    0x01E: ("PUSH", NOSOURCE), 0x01F: ("PUSHF", NOSOURCE),
    0x020: ("OR", INTEGER | UNSIGNED), 0x021: ("MAXSPEED", NOSOURCE | NODEST),
    0x022: ("RND", FLOAT), 0x023: ("ROL", INTEGER), 0x024: ("ROLC", INTEGER),
    0x025: ("ROR", INTEGER), 0x026: ("RORC", INTEGER), 0x027: ("RPTS", INTEGER | NODEST),
    0x028: ("STF", FLOAT | SWAPSRCDST), 0x029: ("STFI", FLOAT | SWAPSRCDST),
    0x02A: ("STI", INTEGER | SWAPSRCDST), 0x02B: ("STII", INTEGER | SWAPSRCDST),
    0x02C: ("SIGI", NOSOURCE | NODEST), 0x02D: ("SUBB", INTEGER), 0x02E: ("SUBC", INTEGER),
    0x02F: ("SUBF", FLOAT),
    0x030: ("SUBI", INTEGER), 0x031: ("SUBRB", INTEGER), 0x032: ("SUBRF", FLOAT),
    0x033: ("SUBRI", INTEGER), 0x034: ("TSTB", INTEGER), 0x035: ("XOR", INTEGER | UNSIGNED),
    0x036: ("IACK", INTEGER | NODEST),
}
THREE_OP = {
    0x040: ("ADDC3", INTEGER), 0x041: ("ADDF3", FLOAT), 0x042: ("ADDI3", INTEGER),
    0x043: ("AND3", INTEGER), 0x044: ("ANDN3", INTEGER), 0x045: ("ASH3", INTEGER),
    0x046: ("CMPF3", FLOAT | NODEST), 0x047: ("CMPI3", INTEGER | NODEST),
    0x048: ("LSH3", INTEGER), 0x049: ("MPYF3", FLOAT), 0x04A: ("MPYI3", INTEGER),
    0x04B: ("OR3", INTEGER), 0x04C: ("SUBB3", INTEGER), 0x04D: ("SUBF3", FLOAT),
    0x04E: ("SUBI3", INTEGER), 0x04F: ("TSTB3", INTEGER), 0x050: ("XOR3", INTEGER),
}
PAR_3OP3OP = {0x100: ("MPYF3", "ADDF3", FLOAT), 0x108: ("MPYF3", "SUBF3", FLOAT),
              0x110: ("MPYI3", "ADDI3", INTEGER), 0x118: ("MPYI3", "SUBI3", INTEGER)}
SRCTABLE = [3, 4, 1, 2, 3, 1, 4, 2, 1, 2, 3, 4, 3, 1, 2, 4]
PAR_STORE = {   # top >> 2 << 2 : (op1, op2, flags)
    0x190: ("ABSF", "STF", FLOAT | NOSOURCE1), 0x194: ("ABSI", "STI", INTEGER | NOSOURCE1),
    0x198: ("ADDF3", "STF", FLOAT), 0x19C: ("ADDI3", "STI", INTEGER),
    0x1A0: ("AND3", "STI", INTEGER), 0x1A4: ("ASH3", "STI", INTEGER),
    0x1A8: ("FIX", "STF", FLOAT | NOSOURCE1), 0x1AC: ("FLOAT", "STF", FLOAT | NOSOURCE1),
    0x1B0: ("LDF", "STF", FLOAT | NOSOURCE1), 0x1B4: ("LDI", "STI", INTEGER | NOSOURCE1),
    0x1B8: ("LSH3", "STI", INTEGER), 0x1BC: ("MPYF3", "STF", FLOAT),
    0x1C0: ("MPYI3", "STI", INTEGER), 0x1C4: ("NEGF", "STF", FLOAT | NOSOURCE1),
    0x1C8: ("NEGI", "STI", INTEGER | NOSOURCE1), 0x1CC: ("NOT", "STI", INTEGER | NOSOURCE1),
    0x1D0: ("OR3", "STI", INTEGER), 0x1D4: ("SUBF3", "STF", FLOAT),
    0x1D8: ("SUBI3", "STI", INTEGER), 0x1DC: ("XOR3", "STI", INTEGER),
}
# The real C3x FIX||STI writes an integer; MAME's text says STF. The decoded
# second half uses the true store type; only mame_text keeps MAME's spelling.
PAR_STORE_TRUE = {0x1A8: "STI"}


def _general_src(op, flags):
    g = (op >> 21) & 3
    if g == 0:
        return Reg(op & 31)
    if g == 1:
        return Direct(op & 0xFFFF)
    if g == 2:
        return _ind(op >> 8, op & 0xFF)
    kind = "f" if flags & FLOAT else ("u" if flags & UNSIGNED else "i")
    return Imm(op & 0xFFFF, kind)


def decode(op: int, pc: int) -> Insn:
    op &= 0xFFFFFFFF
    top = op >> 23
    if top in GENERAL:
        mn, fl = GENERAL[top]
        if top == 0x00C and op & 1:
            mn = "IDLE2"
        if top == 0x021 and op & 1:
            mn = "LOPOWER"
        i = Insn(pc, op, mn, "general", fp=bool(fl & FLOAT))
        i._flags = fl
        d = (op >> 16) & 31
        if fl & SWAPSRCDST:            # store: source register, destination memory
            i.form = "store"
            i.ops = [Reg(d), _general_src(op, fl)]
        else:
            if not fl & NOSOURCE:
                i.ops.append(_general_src(op, fl))
            if not fl & NODEST:
                i.dst = d
                i.ops.append(Reg(d))
            if fl & NOSOURCE and not fl & NODEST:     # POP/PUSH: register only
                i.form = "stack"
        if top in (0x00C, 0x021, 0x02C):
            i.form = "misc"
        i.valid = all(not isinstance(o, Ind) or o.valid for o in i.ops)
        return i
    if top in THREE_OP:
        mn, fl = THREE_OP[top]
        i = Insn(pc, op, mn, "3op", fp=bool(fl & FLOAT))
        i._flags = fl
        s1 = _ind(op >> 8, 1) if (op >> 21) & 1 else Reg((op >> 8) & 31)
        s2 = _ind(op, 1) if (op >> 22) & 1 else Reg(op & 31)
        i.ops = [s1, s2]
        if not fl & NODEST:
            i.dst = (op >> 16) & 31
            i.ops.append(Reg(i.dst))
        i.valid = all(not isinstance(o, Ind) or o.valid for o in i.ops)
        return i
    if 0x080 <= top <= 0x0BF:          # LDFcond / LDIcond
        fpop = top < 0x0A0
        fl = FLOAT if fpop else INTEGER
        i = Insn(pc, op, "LDF" if fpop else "LDI", "cond_load", cond=(op >> 23) & 31, fp=fpop)
        i._flags = fl
        i.dst = (op >> 16) & 31
        i.ops = [_general_src(op, fl), Reg(i.dst)]
        i.valid = all(not isinstance(o, Ind) or o.valid for o in i.ops)
        return i
    if top in (0x0C0, 0x0C1, 0x0C2, 0x0C3):
        return Insn(pc, op, "BR", "branch", [Addr(op & 0xFFFFFF)], cond=0, delayed=top >= 0x0C2)
    if top in (0x0C4, 0x0C5):
        return Insn(pc, op, "CALL", "call", [Addr(op & 0xFFFFFF)], cond=0)
    if top in (0x0C8, 0x0C9):
        return Insn(pc, op, "RPTB", "rptb", [Addr(op & 0xFFFFFF)])
    if top in (0x0CC, 0x0CD, 0x0CE, 0x0CF):
        return Insn(pc, op, "SWI", "misc")
    cond = (op >> 16) & 31
    dl = bool((op >> 21) & 1)
    if top == 0x0D0:
        return Insn(pc, op, "B", "branch", [Reg(op & 31)], cond=cond, delayed=dl)
    if top == 0x0D4:
        return Insn(pc, op, "B", "branch", [Addr((pc + (3 if dl else 1) + _sext16(op)) & 0xFFFFFF)],
                    cond=cond, delayed=dl)
    if 0x0D8 <= top <= 0x0DB:
        return Insn(pc, op, "DB", "dbranch", [Reg(8 + ((op >> 22) & 7)), Reg(op & 31)], cond=cond, delayed=dl)
    if 0x0DC <= top <= 0x0DF:
        return Insn(pc, op, "DB", "dbranch",
                    [Reg(8 + ((op >> 22) & 7)), Addr((pc + (3 if dl else 1) + _sext16(op)) & 0xFFFFFF)],
                    cond=cond, delayed=dl)
    if top == 0x0E0:
        return Insn(pc, op, "CALL", "call", [Reg(op & 31)], cond=cond)
    if top == 0x0E4:
        return Insn(pc, op, "CALL", "call", [Addr((pc + 1 + _sext16(op)) & 0xFFFFFF)], cond=cond)
    if 0x0E8 <= top <= 0x0EB:
        return Insn(pc, op, "TRAP", "trap", [Trapn(op & 31)], cond=cond)
    if top == 0x0F0:
        return Insn(pc, op, "RETI", "ret", cond=cond)
    if top == 0x0F1:
        return Insn(pc, op, "RETS", "ret", cond=cond)
    if 0x100 <= top <= 0x11F:
        base = top & ~7
        m1, m2, fl = PAR_3OP3OP[base]
        s = SRCTABLE[((op >> 24) & 3) * 4:][:4]
        src = {1: Reg((op >> 19) & 7), 2: Reg((op >> 16) & 7), 3: _ind(op >> 8, 1), 4: _ind(op, 1)}
        d1, d2 = (op >> 23) & 1, 2 + ((op >> 22) & 1)
        fpop = bool(fl & FLOAT)
        a = Insn(pc, op, m1, "3op", [src[s[0]], src[s[1]], Reg(d1)], dst=d1, fp=fpop)
        b = Insn(pc, op, m2, "3op", [src[s[2]], src[s[3]], Reg(d2)], dst=d2, fp=fpop)
        a.par = b
        a.form = "par"
        a._ptype = "3op3op"
        a.valid = src[3].valid and src[4].valid
        return a
    if 0x180 <= top <= 0x18F:
        base = top & ~3
        fpop = base in (0x180, 0x188)
        st = "STF" if fpop else "STI"
        ld = "LDF" if fpop else "LDI"
        if base in (0x180, 0x184):     # store || store
            dst1, dst2 = _ind(op >> 8, 1), _ind(op, 1)
            a = Insn(pc, op, st, "store", [Reg((op >> 22) & 7), dst2], fp=fpop)
            b = Insn(pc, op, st, "store", [Reg((op >> 16) & 7), dst1], fp=fpop)
            a._ptype = "storestore"
        else:                          # load || load
            src1, src2 = _ind(op >> 8, 1), _ind(op, 1)
            d2, d1 = (op >> 22) & 7, (op >> 19) & 7
            a = Insn(pc, op, ld, "general", [src2, Reg(d2)], dst=d2, fp=fpop)
            b = Insn(pc, op, ld, "general", [src1, Reg(d1)], dst=d1, fp=fpop)
            a._ptype = "loadload"
        a.par = b
        a.form = "par"
        a.valid = _ind(op >> 8, 1).valid and _ind(op, 1).valid
        return a
    if 0x190 <= top <= 0x1DF:
        base = top & ~3
        m1, m2, fl = PAR_STORE[base]
        fpop = bool(fl & FLOAT) and base != 0x1AC   # FLOAT: integer source, float result
        d1, s1, s3 = (op >> 22) & 7, (op >> 19) & 7, (op >> 16) & 7
        dst2, src2 = _ind(op >> 8, 1), _ind(op, 1)
        if fl & NOSOURCE1:
            a = Insn(pc, op, m1, "general", [src2, Reg(d1)], dst=d1, fp=bool(fl & FLOAT))
        else:
            a = Insn(pc, op, m1, "3op", [Reg(s1), src2, Reg(d1)], dst=d1, fp=bool(fl & FLOAT))
        m2t = PAR_STORE_TRUE.get(base, m2)
        b = Insn(pc, op, m2t, "store", [Reg(s3), dst2], fp=(m2t == "STF"))
        a._flags = fl
        a._m2 = m2
        a._ptype = "3opstore"
        a.par = b
        a.form = "par"
        a.valid = dst2.valid and src2.valid
        return a
    return Insn(pc, op, "", "illegal", valid=False)


# ---- MAME-compatible text --------------------------------------------------
def _ind_text(o: Ind, signed_disp: bool):
    disp = o.disp
    if signed_disp and disp >= 0x80:
        disp -= 0x100
    if disp < 0:
        ds = "(-%X)" % (-disp & 0xFFFF)
    elif disp > 0:
        ds = "(%X)" % disp
    else:
        ds = ""
    m, ar = o.mode, o.ar
    pre = ["*+AR%d", "*-AR%d", "*++AR%d", "*--AR%d", "*AR%d++", "*AR%d--", "*AR%d++", "*AR%d--"]
    if m < 8:
        return (pre[m] % ar) + ds + ("%" if m >= 6 else "")
    if m < 24:
        ir = "(IR0)" if m < 16 else "(IR1)"
        k = m & 7
        return (pre[k] % ar) + ir + ("%" if k >= 6 else "")
    if m == 24:
        return "*AR%d" % ar
    if m == 25:
        return "*AR%d++(IR0)B" % ar
    if m >= 28:
        return REGNAME[((m << 3) | ar) & 31]
    return "(unknown mode)"


def _c_float(raw):
    """MAME's append_immediate float text (%8f of the expanded short float)."""
    data = raw & 0xFFFF
    exp = (_sext16(data) >> 12) + 127
    e = ((data & 0x0800) << 20) + ((exp << 23) & 0x7F800000)
    if data == 0x8000:
        e = 0
    elif not data & 0x0800:
        e += (data & 0x0FFF) << 12
    else:
        e += (-data & 0x0FFF) << 12
    e &= 0xFFFFFFFF
    f = struct.unpack("<f", struct.pack("<I", e))[0]
    if f != f:
        return "%8s" % ("-nan" if e >> 31 else "nan")
    if f in (float("inf"), float("-inf")):
        return "%8s" % ("-inf" if f < 0 else "inf")
    return "%8f" % f


def _opnd_text(o, signed_disp=True):
    if isinstance(o, Reg):
        return REGNAME[o.n]
    if isinstance(o, Direct):
        return "($%04X)" % o.off
    if isinstance(o, Ind):
        return _ind_text(o, signed_disp)
    if isinstance(o, Imm):
        if o.kind == "f":
            return _c_float(o.raw)
        if o.kind == "i" and o.raw & 0x8000:
            return "-$%04X" % (-o.raw & 0xFFFF)
        return "$%04X" % o.raw
    if isinstance(o, Addr):
        return "$%06X" % o.a
    if isinstance(o, Trapn):
        return "$%02X" % o.n
    raise TypeError(o)


def mame_text(i: Insn) -> str:
    op = i.op
    if i.form == "illegal":
        return ""
    if i.form == "par":
        a, b = i, i.par
        t = a._ptype
        if t == "3op3op":
            return "%s %s,%s,R%d || %s %s,%s,R%d" % (
                a.mn, _opnd_text(a.ops[0]), _opnd_text(a.ops[1]), a.dst,
                b.mn, _opnd_text(b.ops[0]), _opnd_text(b.ops[1]), b.dst)
        if t == "storestore":
            return "%s %s,%s || %s %s,%s" % (a.mn, _opnd_text(a.ops[0]), _opnd_text(a.ops[1]),
                                             b.mn, _opnd_text(b.ops[0]), _opnd_text(b.ops[1]))
        if t == "loadload":
            return "%s %s,R%d || %s %s,R%d" % (a.mn, _opnd_text(a.ops[0]), a.dst,
                                               b.mn, _opnd_text(b.ops[0]), b.dst)
        m2 = a._m2
        if a._flags & NOSOURCE1:
            return "%s %s,R%d || %s %s,%s" % (a.mn, _opnd_text(a.ops[0]), a.dst,
                                              m2, _opnd_text(b.ops[0]), _opnd_text(b.ops[1]))
        return "%s %s,%s,R%d || %s %s,%s" % (a.mn, _opnd_text(a.ops[0]), _opnd_text(a.ops[1]), a.dst,
                                             m2, _opnd_text(b.ops[0]), _opnd_text(b.ops[1]))
    if i.form in ("general", "store", "stack", "misc") and i.mn not in ("SWI",):
        fl = i._flags
        s = "%-6s" % i.mn
        if fl & SWAPSRCDST:
            return s + REGNAME[(op >> 16) & 31] + "," + _opnd_text(i.ops[1])
        parts = []
        if not fl & NOSOURCE:
            parts.append(_opnd_text(i.ops[0]))
        if not fl & NODEST:
            parts.append(REGNAME[(op >> 16) & 31])
        return s + ",".join(parts)
    if i.form == "cond_load":
        s = "%-6s" % (i.mn + COND[i.cond])
        return s + _opnd_text(i.ops[0]) + "," + REGNAME[i.dst]
    if i.form == "3op":
        s = "%-6s" % i.mn
        return s + ",".join(_opnd_text(o) for o in i.ops)
    if i.mn == "SWI":
        return "SWI"
    if i.mn == "BR":
        return ("BRD   " if i.delayed else "BR    ") + _opnd_text(i.ops[0])
    if i.mn in ("CALL",) and i.cond == 0 and (op >> 23) in (0x0C4, 0x0C5):
        return "CALL  " + _opnd_text(i.ops[0])
    if i.mn == "RPTB":
        return "RPTB  " + _opnd_text(i.ops[0])
    if i.mn == "B":
        return "%-6s%s" % ("B" + COND[i.cond] + ("D" if i.delayed else ""), _opnd_text(i.ops[0]))
    if i.mn == "DB":
        return "%-6sAR%d,%s" % ("DB" + COND[i.cond] + ("D" if i.delayed else ""), i.ops[0].n - 8,
                                _opnd_text(i.ops[1]))
    if i.mn == "CALL":
        return "%-6s%s" % ("CALL" + COND[i.cond], _opnd_text(i.ops[0]))
    if i.mn == "TRAP":
        return "%-6s%s" % ("TRAP" + COND[i.cond], _opnd_text(i.ops[0]))
    if i.mn in ("RETI", "RETS"):
        return i.mn + COND[i.cond]
    raise ValueError(i)
