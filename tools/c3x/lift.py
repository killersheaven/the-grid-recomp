"""TMS320C32 -> C static lifter for Zeus 2 / The Grid (killersheaven).

Emits PC-dispatched C basic blocks from find_functions.py outputs using
decode.py and runtime/c3x_cpu.h (no MAME at runtime). See PLAN.md section 3.

Usage:
  python -I tools/c3x/lift.py <maindata.bin> <functions_dir> <out_dir>
         [--chunks 32] [--compile] [--opt -O2] [--jobs 8]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from decode import Addr, Direct, Imm, Ind, Reg, decode  # noqa: E402

RAM_WORDS = 0x40000
ROM_CODE_LO = 0xA40000
ROM_CODE_HI = 0xA50000
UNSIGNED_IMM_OPS = {"AND", "ANDN", "NOT", "OR", "TSTB", "XOR", "RPTS"}


def canon(addr: int) -> int:
    if 0x400000 <= addr < 0x400000 + RAM_WORDS:
        return addr - 0x400000
    return addr


class Image:
    def __init__(self, path: str):
        raw = open(path, "rb").read()
        self.rom = struct.unpack("<%dI" % (len(raw) // 4), raw)
        self.ram = self.rom[:RAM_WORDS]

    def read(self, addr: int):
        if 0 <= addr < RAM_WORDS:
            return self.ram[addr]
        if 0x400000 <= addr < 0x400000 + RAM_WORDS:
            return self.ram[addr - 0x400000]
        if 0xA00000 <= addr < 0xA00000 + len(self.rom):
            return self.rom[addr - 0xA00000]
        return None


def ind_valid(o) -> bool:
    return not isinstance(o, Ind) or o.mode <= 25


def insn_valid(ins) -> bool:
    if not ins.valid or ins.form == "illegal":
        return False
    for o in ins.ops:
        if not ind_valid(o):
            return False
    if ins.par is not None:
        for o in ins.par.ops:
            if not ind_valid(o):
                return False
    return True


def expr_dir(o: Direct) -> str:
    return "(((C3X_I(c, C3X_DP) & 0xFFu) << 16) | 0x%04Xu)" % (o.off & 0xFFFF)


def expr_ea(o: Ind) -> str:
    return "c3x_ea(c, %d, %d, %du)" % (o.mode, o.ar, o.disp)


def expr_int_src(o, mn: str) -> str:
    if isinstance(o, Reg):
        return "C3X_I(c, %d)" % o.n
    if isinstance(o, Direct):
        return "c3x_host_read(c, %s)" % expr_dir(o)
    if isinstance(o, Ind):
        return "c3x_host_read(c, %s)" % expr_ea(o)
    if isinstance(o, Imm):
        if mn in UNSIGNED_IMM_OPS:
            return "0x%04Xu" % (o.raw & 0xFFFF)
        return "0x%08Xu" % (o.value & 0xFFFFFFFF)
    raise TypeError(o)


def expr_fp_src(o) -> str:
    if isinstance(o, Reg):
        return "c->r[%d]" % (o.n & 7)
    if isinstance(o, Direct):
        return "c3x_reg_long(c3x_host_read(c, %s))" % expr_dir(o)
    if isinstance(o, Ind):
        return "c3x_reg_long(c3x_host_read(c, %s))" % expr_ea(o)
    if isinstance(o, Imm):
        return "c3x_reg_short(0x%04Xu)" % (o.raw & 0xFFFF)
    raise TypeError(o)


def emit_general(ins, out):
    mn = ins.mn
    d = ins.dst
    if mn in ("ROL", "ROLC", "ROR", "RORC"):
        left = 1 if mn in ("ROL", "ROLC") else 0
        tc = 1 if mn in ("ROLC", "RORC") else 0
        out.append("    c3x_rot(c, %d, %d, %d);" % (d, left, tc))
        return
    if mn == "NOP":
        if ins.ops and isinstance(ins.ops[0], Ind):
            out.append("    (void)c3x_host_read(c, %s);" % expr_ea(ins.ops[0]))
        return
    if mn == "IACK":
        s = ins.ops[0]
        ea = expr_dir(s) if isinstance(s, Direct) else expr_ea(s)
        out.append("    c3x_iack(c, %s);" % ea)
        return
    if mn == "RPTS":
        out.append("    C3X_I(c, C3X_RC) = %s; C3X_I(c, C3X_RS) = 0x%06Xu; C3X_I(c, C3X_RE) = 0x%06Xu; C3X_I(c, C3X_ST) |= C3X_RM;"
                   % (expr_int_src(ins.ops[0], "RPTS"), ins.pc + 1, ins.pc + 1))
        return
    src = ins.ops[0]
    if mn == "LDM":
        if isinstance(src, Reg):
            out.append("    c3x_ldm(c, %d, c->r[%d].man);" % (d, src.n & 7))
        elif isinstance(src, Direct):
            out.append("    c3x_ldm(c, %d, c3x_host_read(c, %s));" % (d, expr_dir(src)))
        elif isinstance(src, Ind):
            out.append("    c3x_ldm(c, %d, c3x_host_read(c, %s));" % (d, expr_ea(src)))
        elif isinstance(src, Imm):
            out.append("    c3x_ldm(c, %d, c3x_reg_short(0x%04Xu).man);" % (d, src.raw & 0xFFFF))
        return
    if mn in ("LDF", "LDFI"):
        out.append("    c3x_ldf(c, %d, %s);" % (d, expr_fp_src(src)))
        return
    if mn == "LDE":
        out.append("    c3x_lde(c, %d, %s);" % (d, expr_fp_src(src)))
        return
    if mn == "ABSF":
        out.append("    c3x_absf(c, %d, %s);" % (d, expr_fp_src(src)))
        return
    if mn == "NEGF":
        out.append("    c3x_negf_op(c, %d, %s);" % (d, expr_fp_src(src)))
        return
    if mn == "NORM":
        out.append("    c3x_norm_op(c, %d, %s);" % (d, expr_fp_src(src)))
        return
    if mn == "RND":
        out.append("    c3x_rnd_op(c, %d, %s);" % (d, expr_fp_src(src)))
        return
    if mn == "FIX":
        out.append("    c3x_fix(c, %d, %s);" % (d, expr_fp_src(src)))
        return
    if mn == "ADDF":
        out.append("    { c3x_reg _s = %s; c3x_addf_op(c, %d, c->r[%d], _s); }" % (expr_fp_src(src), d, d & 7))
        return
    if mn == "SUBF":
        out.append("    { c3x_reg _s = %s; c3x_subf_op(c, %d, c->r[%d], _s); }" % (expr_fp_src(src), d, d & 7))
        return
    if mn == "SUBRF":
        out.append("    { c3x_reg _s = %s; c3x_subf_op(c, %d, _s, c->r[%d]); }" % (expr_fp_src(src), d, d & 7))
        return
    if mn == "MPYF":
        out.append("    { c3x_reg _s = %s; c3x_mpyf_op(c, %d, c->r[%d], _s); }" % (expr_fp_src(src), d, d & 31))
        return
    if mn == "CMPF":
        out.append("    { c3x_reg _s = %s; c3x_cmpf(c, c->r[%d], _s); }" % (expr_fp_src(src), d & 7))
        return
    # Integer general ops (evaluate src first so Ind updates AR before reading dst)
    se = expr_int_src(src, mn)
    if mn in ("LDI", "LDII"):
        out.append("    c3x_ldi(c, %d, %s);" % (d, se))
    elif mn == "FLOAT":
        out.append("    c3x_float(c, %d, %s);" % (d, se))
    elif mn == "ABSI":
        out.append("    c3x_absi(c, %d, %s);" % (d, se))
    elif mn == "NEGI":
        out.append("    c3x_negi(c, %d, %s);" % (d, se))
    elif mn == "NEGB":
        out.append("    c3x_negb(c, %d, %s);" % (d, se))
    elif mn == "NOT":
        out.append("    c3x_logic(c, %d, ~(%s));" % (d, se))
    elif mn == "SUBC":
        out.append("    { uint32_t _s = %s; c3x_subc(c, %d, _s); }" % (se, d))
    elif mn == "ADDI":
        out.append("    { uint32_t _s = %s; c3x_addi(c, %d, C3X_I(c, %d), _s); }" % (se, d, d))
    elif mn == "ADDC":
        out.append("    { uint32_t _s = %s; c3x_addc(c, %d, C3X_I(c, %d), _s); }" % (se, d, d))
    elif mn == "SUBI":
        out.append("    { uint32_t _s = %s; c3x_subi(c, %d, C3X_I(c, %d), _s); }" % (se, d, d))
    elif mn == "SUBRI":
        out.append("    { uint32_t _s = %s; c3x_subi(c, %d, _s, C3X_I(c, %d)); }" % (se, d, d))
    elif mn == "SUBB":
        out.append("    { uint32_t _s = %s; c3x_subb(c, %d, C3X_I(c, %d), _s); }" % (se, d, d))
    elif mn == "SUBRB":
        out.append("    { uint32_t _s = %s; c3x_subb(c, %d, _s, C3X_I(c, %d)); }" % (se, d, d))
    elif mn == "MPYI":
        out.append("    { uint32_t _s = %s; c3x_mpyi(c, %d, C3X_I(c, %d), _s); }" % (se, d, d))
    elif mn == "AND":
        out.append("    { uint32_t _s = %s; c3x_logic(c, %d, C3X_I(c, %d) & _s); }" % (se, d, d))
    elif mn == "ANDN":
        out.append("    { uint32_t _s = %s; c3x_logic(c, %d, C3X_I(c, %d) & ~_s); }" % (se, d, d))
    elif mn == "OR":
        out.append("    { uint32_t _s = %s; c3x_logic(c, %d, C3X_I(c, %d) | _s); }" % (se, d, d))
    elif mn == "XOR":
        out.append("    { uint32_t _s = %s; c3x_logic(c, %d, C3X_I(c, %d) ^ _s); }" % (se, d, d))
    elif mn == "ASH":
        out.append("    { uint32_t _s = %s; c3x_ash(c, %d, C3X_I(c, %d), _s); }" % (se, d, d))
    elif mn == "LSH":
        out.append("    { uint32_t _s = %s; c3x_lsh(c, %d, C3X_I(c, %d), _s); }" % (se, d, d))
    elif mn == "CMPI":
        out.append("    { uint32_t _s = %s; c3x_cmpi(c, C3X_I(c, %d), _s); }" % (se, d))
    elif mn == "TSTB":
        out.append("    { uint32_t _s = %s; c3x_tstb(c, C3X_I(c, %d), _s); }" % (se, d))
    else:
        raise ValueError("unhandled general op: %s" % mn)


def emit_store(ins, out):
    sreg = ins.ops[0].n
    dst = ins.ops[1]
    ea = expr_dir(dst) if isinstance(dst, Direct) else expr_ea(dst)
    if ins.mn in ("STF", "STFI"):
        out.append("    { uint32_t _ea = %s; c3x_host_write(c, _ea, c3x_to_long(&c->r[%d])); }" % (ea, sreg & 7))
    elif ins.mn in ("STI", "STII"):
        out.append("    { uint32_t _ea = %s; c3x_host_write(c, _ea, C3X_I(c, %d)); }" % (ea, sreg))
    else:
        raise ValueError(ins.mn)


def emit_stack(ins, out):
    d = ins.dst
    if ins.mn == "POP":
        out.append("    c3x_ldi(c, %d, c3x_pop(c));" % d)
    elif ins.mn == "POPF":
        out.append("    c3x_popf(c, %d);" % d)
    elif ins.mn == "PUSH":
        out.append("    c3x_push(c, C3X_I(c, %d));" % d)
    elif ins.mn == "PUSHF":
        out.append("    c3x_pushf(c, %d);" % d)
    else:
        raise ValueError(ins.mn)


def emit_cond_load(ins, out):
    src = ins.ops[0]
    d = ins.dst
    cond = ins.cond
    if ins.mn == "LDF":
        d7 = d & 7
        if cond == 0:
            if isinstance(src, Reg):
                out.append("    c->r[%d] = c->r[%d];" % (d7, src.n & 7))
            elif isinstance(src, Direct):
                out.append("    c3x_from_long(&c->r[%d], c3x_host_read(c, %s));" % (d7, expr_dir(src)))
            elif isinstance(src, Ind):
                out.append("    c3x_from_long(&c->r[%d], c3x_host_read(c, %s));" % (d7, expr_ea(src)))
            elif isinstance(src, Imm):
                out.append("    c3x_from_short(&c->r[%d], 0x%04Xu);" % (d7, src.raw & 0xFFFF))
        else:
            if isinstance(src, Reg):
                out.append("    if (c3x_cond(c, %d)) c->r[%d] = c->r[%d];" % (cond, d7, src.n & 7))
            elif isinstance(src, Direct):
                out.append("    if (c3x_cond(c, %d)) c3x_from_long(&c->r[%d], c3x_host_read(c, %s));" % (cond, d7, expr_dir(src)))
            elif isinstance(src, Ind):
                out.append("    if (c3x_cond(c, %d)) { uint32_t _ea = %s; c3x_from_long(&c->r[%d], c3x_host_read(c, _ea)); } else { (void)%s; }" % (cond, expr_ea(src), d7, expr_ea(src)))
            elif isinstance(src, Imm):
                out.append("    if (c3x_cond(c, %d)) c3x_from_short(&c->r[%d], 0x%04Xu);" % (cond, d7, src.raw & 0xFFFF))
    else:  # LDIcond: memory reads & AR updates happen unconditionally in MAME
        if isinstance(src, Reg):
            if cond == 0:
                out.append("    c3x_set_reg(c, %d, C3X_I(c, %d));" % (d, src.n))
            else:
                out.append("    if (c3x_cond(c, %d)) c3x_set_reg(c, %d, C3X_I(c, %d));" % (cond, d, src.n))
        elif isinstance(src, Imm):
            iv = "0x%08Xu" % (src.value & 0xFFFFFFFF)
            if cond == 0:
                out.append("    c3x_set_reg(c, %d, %s);" % (d, iv))
            else:
                out.append("    if (c3x_cond(c, %d)) c3x_set_reg(c, %d, %s);" % (cond, d, iv))
        else:
            ea = expr_dir(src) if isinstance(src, Direct) else expr_ea(src)
            if cond == 0:
                out.append("    c3x_set_reg(c, %d, c3x_host_read(c, %s));" % (d, ea))
            else:
                out.append("    { uint32_t _v = c3x_host_read(c, %s); if (c3x_cond(c, %d)) c3x_set_reg(c, %d, _v); }" % (ea, cond, d))


def emit_3op(ins, out):
    mn = ins.mn
    s1, s2 = ins.ops[0], ins.ops[1]
    d = ins.dst
    lines = ["    {"]
    if ins.fp:
        if isinstance(s1, Ind) and isinstance(s2, Ind):
            lines.append("        uint32_t _na, _ea1 = c3x_ea_calc(c, %d, %d, 1u, &_na);" % (s1.mode, s1.ar))
            lines.append("        uint32_t _w1 = c3x_host_read(c, _ea1);")
            lines.append("        uint32_t _w2 = c3x_host_read(c, %s);" % expr_ea(s2))
            lines.append("        if (c3x_mode_modifies(%d)) C3X_I(c, C3X_AR0 + %d) = _na;" % (s1.mode, s1.ar))
            lines.append("        c3x_reg _a = c3x_reg_long(_w1), _b = c3x_reg_long(_w2);")
        elif isinstance(s1, Ind):
            lines.append("        c3x_reg _a = c3x_reg_long(c3x_host_read(c, %s)), _b = c->r[%d];" % (expr_ea(s1), s2.n & 7))
        elif isinstance(s2, Ind):
            lines.append("        c3x_reg _b = c3x_reg_long(c3x_host_read(c, %s)), _a = c->r[%d];" % (expr_ea(s2), s1.n & 7))
        else:
            lines.append("        c3x_reg _a = c->r[%d], _b = c->r[%d];" % (s1.n & 7, s2.n & 7))
        if mn == "ADDF3":
            lines.append("        c3x_addf_op(c, %d, _a, _b);" % d)
        elif mn == "SUBF3":
            lines.append("        c3x_subf_op(c, %d, _a, _b);" % d)
        elif mn == "MPYF3":
            lines.append("        c3x_mpyf_op(c, %d, _a, _b);" % (d & 7))
        elif mn == "CMPF3":
            lines.append("        c3x_cmpf(c, _a, _b);")
        else:
            raise ValueError(mn)
    else:
        if isinstance(s1, Ind) and isinstance(s2, Ind):
            lines.append("        uint32_t _na, _ea1 = c3x_ea_calc(c, %d, %d, 1u, &_na);" % (s1.mode, s1.ar))
            lines.append("        uint32_t _a = c3x_host_read(c, _ea1);")
            lines.append("        uint32_t _b = c3x_host_read(c, %s);" % expr_ea(s2))
            lines.append("        if (c3x_mode_modifies(%d)) C3X_I(c, C3X_AR0 + %d) = _na;" % (s1.mode, s1.ar))
        elif isinstance(s1, Ind):
            lines.append("        uint32_t _a = c3x_host_read(c, %s), _b = C3X_I(c, %d);" % (expr_ea(s1), s2.n))
        elif isinstance(s2, Ind):
            lines.append("        uint32_t _b = c3x_host_read(c, %s), _a = C3X_I(c, %d);" % (expr_ea(s2), s1.n))
        else:
            lines.append("        uint32_t _a = C3X_I(c, %d), _b = C3X_I(c, %d);" % (s1.n, s2.n))
        if mn == "ADDI3":
            lines.append("        c3x_addi(c, %d, _a, _b);" % d)
        elif mn == "ADDC3":
            lines.append("        c3x_addc(c, %d, _a, _b);" % d)
        elif mn == "SUBI3":
            lines.append("        c3x_subi(c, %d, _a, _b);" % d)
        elif mn == "SUBB3":
            lines.append("        c3x_subb(c, %d, _a, _b);" % d)
        elif mn == "MPYI3":
            lines.append("        c3x_mpyi(c, %d, _a, _b);" % d)
        elif mn == "AND3":
            lines.append("        c3x_logic(c, %d, _a & _b);" % d)
        elif mn == "ANDN3":
            lines.append("        c3x_logic(c, %d, _a & ~_b);" % d)
        elif mn == "OR3":
            lines.append("        c3x_logic(c, %d, _a | _b);" % d)
        elif mn == "XOR3":
            lines.append("        c3x_logic(c, %d, _a ^ _b);" % d)
        elif mn == "ASH3":
            lines.append("        c3x_ash(c, %d, _a, _b);" % d)
        elif mn == "LSH3":
            lines.append("        c3x_lsh(c, %d, _a, _b);" % d)
        elif mn == "CMPI3":
            lines.append("        c3x_cmpi(c, _a, _b);")
        elif mn == "TSTB3":
            lines.append("        c3x_tstb(c, _a, _b);")
        else:
            raise ValueError(mn)
    lines.append("    }")
    out.extend(lines)


def emit_par(ins, out):
    op = ins.op
    ptype = ins._ptype
    m_hi, ar_hi = (op >> 11) & 31, (op >> 8) & 7
    m_lo, ar_lo = (op >> 3) & 31, op & 7
    s1, s2 = (op >> 19) & 7, (op >> 16) & 7
    d3op = (op >> 22) & 7
    lines = ["    {"]
    if ptype == "3op3op":
        d1, d2 = (op >> 23) & 1, 2 | ((op >> 22) & 1)
        pat = (op >> 24) & 3
        lines.append("        uint32_t _na, _ea3 = c3x_ea_calc(c, %d, %d, 1u, &_na);" % (m_hi, ar_hi))
        lines.append("        uint32_t _w3 = c3x_host_read(c, _ea3);")
        lines.append("        uint32_t _w4 = c3x_host_read(c, c3x_ea(c, %d, %d, 1u));" % (m_lo, ar_lo))
        if ins.fp:
            lines.append("        c3x_reg _r1 = c->r[%d], _r2 = c->r[%d], _r3 = c3x_reg_long(_w3), _r4 = c3x_reg_long(_w4);" % (s1, s2))
            ma = "_r1" if pat == 2 else "_r3"
            mb = "_r4" if pat == 0 else ("_r2" if pat == 2 else "_r1")
            aa = ["_r1", "_r4", "_r3", "_r2"][pat]
            ab = "_r2" if pat < 2 else "_r4"
            fn = "c3x_mpyaddf" if ins.par.mn == "ADDF3" else "c3x_mpysubf"
            lines.append("        %s(c, %d, %s, %s, %d, %s, %s);" % (fn, d1, ma, mb, d2, aa, ab))
        else:
            lines.append("        uint32_t _i1 = C3X_I(c, %d), _i2 = C3X_I(c, %d);" % (s1, s2))
            ma = "_i1" if pat == 2 else "_w3"
            mb = "_w4" if pat == 0 else ("_i2" if pat == 2 else "_i1")
            aa = ["_i1", "_w4", "_w3", "_i2"][pat]
            ab = "_i2" if pat < 2 else "_w4"
            fn = "c3x_mpyaddi" if ins.par.mn == "ADDI3" else "c3x_mpysubi"
            lines.append("        %s(c, %d, %s, %s, %d, %s, %s);" % (fn, d1, ma, mb, d2, aa, ab))
        lines.append("        if (c3x_mode_modifies(%d)) C3X_I(c, C3X_AR0 + %d) = _na;" % (m_hi, ar_hi))
    elif ptype == "storestore":
        lines.append("        uint32_t _na, _ea1 = c3x_ea_calc(c, %d, %d, 1u, &_na);" % (m_hi, ar_hi))
        if ins.fp:
            lines.append("        c3x_host_write(c, _ea1, c3x_to_long(&c->r[%d]));" % s2)
            lines.append("        c3x_host_write(c, c3x_ea(c, %d, %d, 1u), c3x_to_long(&c->r[%d]));" % (m_lo, ar_lo, d3op))
        else:
            lines.append("        c3x_host_write(c, _ea1, C3X_I(c, %d));" % s2)
            lines.append("        c3x_host_write(c, c3x_ea(c, %d, %d, 1u), C3X_I(c, %d));" % (m_lo, ar_lo, d3op))
        lines.append("        if (c3x_mode_modifies(%d)) C3X_I(c, C3X_AR0 + %d) = _na;" % (m_hi, ar_hi))
    elif ptype == "loadload":
        lines.append("        uint32_t _na, _ea1 = c3x_ea_calc(c, %d, %d, 1u, &_na);" % (m_hi, ar_hi))
        if ins.fp:
            lines.append("        c3x_from_long(&c->r[%d], c3x_host_read(c, _ea1));" % s1)
            lines.append("        c3x_from_long(&c->r[%d], c3x_host_read(c, c3x_ea(c, %d, %d, 1u)));" % (d3op, m_lo, ar_lo))
        else:
            lines.append("        C3X_I(c, %d) = c3x_host_read(c, _ea1);" % s1)
            lines.append("        C3X_I(c, %d) = c3x_host_read(c, c3x_ea(c, %d, %d, 1u));" % (d3op, m_lo, ar_lo))
        lines.append("        if (c3x_mode_modifies(%d)) C3X_I(c, C3X_AR0 + %d) = _na;" % (m_hi, ar_hi))
    elif ptype == "3opstore":
        stf = (ins.par.mn == "STF")
        lines.append("        uint32_t _stv = %s;" % (("c3x_to_long(&c->r[%d])" % s2) if stf else ("C3X_I(c, %d)" % s2)))
        lines.append("        uint32_t _na, _ea2 = c3x_ea_calc(c, %d, %d, 1u, &_na);" % (m_lo, ar_lo))
        lines.append("        uint32_t _w2 = c3x_host_read(c, _ea2);")
        m1 = ins.mn
        if m1 == "ABSF":
            lines.append("        c3x_absf(c, %d, c3x_reg_long(_w2));" % d3op)
        elif m1 == "ABSI":
            lines.append("        c3x_absi(c, %d, _w2);" % d3op)
        elif m1 == "ADDF3":
            lines.append("        c3x_addf_op(c, %d, c->r[%d], c3x_reg_long(_w2));" % (d3op, s1))
        elif m1 == "ADDI3":
            lines.append("        c3x_addi(c, %d, C3X_I(c, %d), _w2);" % (d3op, s1))
        elif m1 == "AND3":
            lines.append("        c3x_logic(c, %d, C3X_I(c, %d) & _w2);" % (d3op, s1))
        elif m1 == "ASH3":
            lines.append("        c3x_ash(c, %d, _w2, C3X_I(c, %d));" % (d3op, s1))
        elif m1 == "FIX":
            lines.append("        c3x_fix_par(c, %d, _w2);" % d3op)
        elif m1 == "FLOAT":
            lines.append("        c3x_float(c, %d, _w2);" % d3op)
        elif m1 == "LDF":
            lines.append("        c3x_from_long(&c->r[%d], _w2);" % d3op)
        elif m1 == "LDI":
            lines.append("        C3X_I(c, %d) = _w2;" % d3op)
        elif m1 == "LSH3":
            lines.append("        c3x_lsh(c, %d, _w2, C3X_I(c, %d));" % (d3op, s1))
        elif m1 == "MPYF3":
            lines.append("        c3x_mpyf_op(c, %d, c->r[%d], c3x_reg_long(_w2));" % (d3op, s1))
        elif m1 == "MPYI3":
            lines.append("        c3x_mpyi(c, %d, C3X_I(c, %d), _w2);" % (d3op, s1))
        elif m1 == "NEGF":
            lines.append("        c3x_negf_op(c, %d, c3x_reg_long(_w2));" % d3op)
        elif m1 == "NEGI":
            lines.append("        c3x_negi(c, %d, _w2);" % d3op)
        elif m1 == "NOT":
            lines.append("        c3x_logic(c, %d, ~_w2);" % d3op)
        elif m1 == "OR3":
            lines.append("        c3x_logic(c, %d, C3X_I(c, %d) | _w2);" % (d3op, s1))
        elif m1 == "SUBF3":
            lines.append("        c3x_subf_op(c, %d, c3x_reg_long(_w2), c->r[%d]);" % (d3op, s1))
        elif m1 == "SUBI3":
            lines.append("        c3x_subi(c, %d, _w2, C3X_I(c, %d));" % (d3op, s1))
        elif m1 == "XOR3":
            lines.append("        c3x_logic(c, %d, C3X_I(c, %d) ^ _w2);" % (d3op, s1))
        else:
            raise ValueError(m1)
        lines.append("        c3x_host_write(c, c3x_ea(c, %d, %d, 1u), _stv);" % (m_hi, ar_hi))
        lines.append("        if (c3x_mode_modifies(%d)) C3X_I(c, C3X_AR0 + %d) = _na;" % (m_lo, ar_lo))
    else:
        raise ValueError(ptype)
    lines.append("    }")
    out.extend(lines)


def emit_nonbranch(ins, out):
    if not insn_valid(ins):
        out.append("    c->pc = 0x%06Xu; return 0xFFFFFFFFu; /* illegal 0x%08X */" % (ins.pc, ins.op))
        return False
    f = ins.form
    if f == "general":
        emit_general(ins, out)
    elif f == "store":
        emit_store(ins, out)
    elif f == "stack":
        emit_stack(ins, out)
    elif f == "cond_load":
        emit_cond_load(ins, out)
    elif f == "3op":
        emit_3op(ins, out)
    elif f == "par":
        emit_par(ins, out)
    elif f == "misc":
        if ins.mn == "MAXSPEED":
            out.append("    c3x_maxspeed(c, 0);")
        elif ins.mn == "LOPOWER":
            out.append("    c3x_maxspeed(c, 1);")
        elif ins.mn == "SIGI":
            out.append("    c3x_sigi(c);")
        elif ins.mn in ("IDLE", "IDLE2"):
            out.append("    c3x_idle(c);")
        else:
            out.append("    c->pc = 0x%06Xu; return 0xFFFFFFFFu; /* %s */" % (ins.pc, ins.mn))
            return False
    elif f == "rptb":
        out.append("    C3X_I(c, C3X_RS) = 0x%06Xu; C3X_I(c, C3X_RE) = 0x%06Xu; C3X_I(c, C3X_ST) |= C3X_RM;"
                   % (ins.pc + 1, ins.ops[0].a))
    else:
        out.append("    /* skipped %s in slot at 0x%06X */" % (ins.mn, ins.pc))
    return True


def lift_all(img: Image, fn_dir: str, out_dir: str, num_chunks: int):
    cm = open(os.path.join(fn_dir, "code_map.bin"), "rb").read()
    rm = open(os.path.join(fn_dir, "rom_code_map_a40000.bin"), "rb").read()
    code_set = {i for i, b in enumerate(cm) if b in (1, 2)} | {ROM_CODE_LO + i for i, b in enumerate(rm) if b}
    if 0x29000 in code_set:
        for a in range(0xA2900E, 0xA2901F):
            code_set.add(a)

    # Every direct branch and call target should already be in the code map. One that
    # is not means find_functions.py took code for data (usually a callee that never
    # returns, seen as an inline-argument routine: give it an --inline <callee>:noret rule).
    for p in sorted(code_set):
        w = img.read(p)
        if w is None:
            continue
        i = decode(w, p)
        if insn_valid(i) and i.form in ("branch", "dbranch", "call") and isinstance(i.ops[-1], Addr):
            t = canon(i.ops[-1].a)
            if t not in code_set and (t < RAM_WORDS or ROM_CODE_LO <= t < ROM_CODE_HI):
                print("warning: %06X %s to %06X, which is not in the code map" % (p, i.mn, t))

    entries = set()
    # 1. Functions
    for line in open(os.path.join(fn_dir, "functions.txt")):
        if line.startswith("#") or not line.strip():
            continue
        entries.add(canon(int(line.split()[0], 16)))
    # 2. Switch tables
    st_path = os.path.join(fn_dir, "switch_tables.txt")
    if os.path.exists(st_path):
        for line in open(st_path):
            if line.startswith("#") or not line.strip():
                continue
            parts = line.split()
            base, cnt = int(parts[1], 16), int(parts[2])
            for k in range(cnt):
                v = img.read(base + k)
                if v is not None:
                    entries.add(canon(v))
    # 3. Inline call resume sites
    ic_path = os.path.join(fn_dir, "inline_calls.txt")
    if os.path.exists(ic_path):
        for line in open(ic_path):
            if line.startswith("#") or not line.strip():
                continue
            parts = line.split()
            site, kind, skip = int(parts[0], 16), parts[2], int(parts[3])
            if kind in ("fixed", "zlist", "calltab", "counted") and skip >= 0:
                entries.add(canon(site + 1 + skip))

    # 4. Scan every code word for control-flow targets, fallthroughs, and RPTB endpoints
    rptb_ends = set()
    decoded = {}
    for pc in sorted(code_set):
        w = img.read(pc)
        if w is None:
            continue
        ins = decode(w, pc)
        decoded[pc] = ins
        if (pc - 1) not in code_set:
            entries.add(pc)
        if not insn_valid(ins):
            entries.add(pc + 1)
            continue
        if ins.mn == "RPTB":
            re_addr = ins.ops[0].a
            if re_addr in code_set:
                rptb_ends.add(re_addr)
                entries.add(pc + 1)
                entries.add(re_addr + 1)
        elif ins.mn == "RPTS":
            if pc < RAM_WORDS and cm[pc] == 2 and (pc + 1) in code_set:
                rptb_ends.add(pc + 1)
                entries.add(pc + 1)
            entries.add(pc + 2)
        elif ins.form in ("branch", "dbranch"):
            tgt = ins.ops[-1]
            if isinstance(tgt, Addr):
                entries.add(canon(tgt.a))
            entries.add(pc + (4 if ins.delayed else 1))
            if ins.delayed:      # a branch or call in a slot runs normally when this one is not taken
                for k in (1, 2, 3):
                    sw = img.read(pc + k)
                    if sw is not None and decode(sw, pc + k).form in ("branch", "dbranch", "call", "ret", "trap"):
                        entries.add(pc + k)
        elif ins.form == "call":
            tgt = ins.ops[0]
            if isinstance(tgt, Addr):
                entries.add(canon(tgt.a))
            entries.add(pc + 1)
        elif ins.form in ("trap", "ret") or ins.mn in ("IDLE", "IDLE2", "SWI"):
            entries.add(pc + 1)

    block_entries = sorted(e for e in entries if e in code_set)
    entry_set = set(block_entries)

    stats = {"blocks": len(block_entries), "insns": 0, "rptb_ends": len(rptb_ends),
             "rpts": 0, "delayed": 0, "illegal": 0}

    def emit_block(start_pc: int) -> str:
        lines = ["uint32_t c3x_blk_%06X(c3x_cpu *c) {" % start_pc]
        pc = start_pc
        blk_insns = 0
        while True:
            if pc != start_pc and pc in entry_set:
                if blk_insns > 0:
                    lines.append("    c3x_burn(c, %d);" % blk_insns)
                lines.append("    return 0x%06Xu;" % pc)
                break
            ins = decoded.get(pc)
            if ins is None:
                if blk_insns > 0:
                    lines.append("    c3x_burn(c, %d);" % blk_insns)
                lines.append("    return 0x%06Xu;" % pc)
                break
            stats["insns"] += 1
            if not insn_valid(ins):
                stats["illegal"] += 1
                if blk_insns > 0:
                    lines.append("    c3x_burn(c, %d);" % blk_insns)
                lines.append("    c->pc = 0x%06Xu; return 0xFFFFFFFFu; /* illegal 0x%08X */" % (pc, ins.op))
                break
            if ins.mn == "SWI":
                if blk_insns > 0:
                    lines.append("    c3x_burn(c, %d);" % blk_insns)
                lines.append("    c->pc = 0x%06Xu; return 0xFFFFFFFFu; /* SWI */" % pc)
                break
            if ins.mn in ("IDLE", "IDLE2"):
                blk_insns += 1
                lines.append("    c3x_burn(c, %d); c3x_idle(c); return 0x%06Xu;" % (blk_insns, pc + 1))
                break
            if ins.mn == "RPTB":
                blk_insns += 1
                lines.append("    C3X_I(c, C3X_RS) = 0x%06Xu; C3X_I(c, C3X_RE) = 0x%06Xu; C3X_I(c, C3X_ST) |= C3X_RM;"
                             % (pc + 1, ins.ops[0].a))
                pc += 1
                continue
            if ins.mn == "RPTS":
                stats["rpts"] += 1
                blk_insns += 1
                nxt_w = img.read(pc + 1)
                rep = decode(nxt_w, pc + 1) if nxt_w is not None else None
                lines.append("    {")
                lines.append("        C3X_I(c, C3X_RC) = %s;" % expr_int_src(ins.ops[0], "RPTS"))
                lines.append("        C3X_I(c, C3X_RS) = 0x%06Xu; C3X_I(c, C3X_RE) = 0x%06Xu; C3X_I(c, C3X_ST) |= C3X_RM;"
                             % (pc + 1, pc + 1))
                lines.append("        for (;;) {")
                if rep is not None:
                    sub = []
                    emit_nonbranch(rep, sub)
                    lines.extend("        " + s.lstrip() for s in sub)
                lines.append("            c3x_burn(c, 1);")
                lines.append("            if ((int32_t)(--C3X_I(c, C3X_RC)) < 0) { C3X_I(c, C3X_ST) &= ~C3X_RM; break; }")
                lines.append("        }")
                lines.append("    }")
                pc += 2
                continue
            if ins.form == "branch":
                tgt = ins.ops[0]
                fall = pc + (4 if ins.delayed else 1)
                if not ins.delayed:
                    blk_insns += 1
                    lines.append("    c3x_burn(c, %d);" % blk_insns)
                    te = ("0x%06Xu" % tgt.a) if isinstance(tgt, Addr) else ("C3X_I(c, %d)" % tgt.n)
                    if ins.cond == 0:
                        lines.append("    return %s;" % te)
                    else:
                        lines.append("    return c3x_cond(c, %d) ? %s : 0x%06Xu;" % (ins.cond, te, fall))
                else:
                    stats["delayed"] += 1
                    blk_insns += 4
                    lines.append("    {")
                    if ins.cond != 0:
                        lines.append("        int _tk = c3x_cond(c, %d);" % ins.cond)
                    if isinstance(tgt, Reg):
                        lines.append("        uint32_t _tg = C3X_I(c, %d);" % tgt.n)
                        te = "_tg"
                    else:
                        te = "0x%06Xu" % tgt.a
                    for k in (1, 2, 3):
                        sw = img.read(pc + k)
                        if sw is not None:
                            sub = []
                            sl = decode(sw, pc + k)
                            if sl.form in ("branch", "dbranch", "call", "ret", "trap"):
                                if ins.cond != 0 or ins.form == "dbranch":
                                    sub.append("    if (!_tk) { c3x_burn(c, %d); return 0x%06Xu; }" % (blk_insns - 4 + k, pc + k))
                                if sl.form == "call":
                                    sub.append("    if (c3x_cond(c, %d)) c3x_push(c, 0x%06Xu);" % (sl.cond, pc + k + 1))
                            else:
                                emit_nonbranch(sl, sub)
                            lines.extend("        " + s.lstrip() for s in sub)
                    lines.append("        c3x_burn(c, %d);" % blk_insns)
                    if ins.cond == 0:
                        lines.append("        return %s;" % te)
                    else:
                        lines.append("        return _tk ? %s : 0x%06Xu;" % (te, fall))
                    lines.append("    }")
                break
            if ins.form == "dbranch":
                ar_reg, tgt = ins.ops[0].n, ins.ops[1]
                fall = pc + (4 if ins.delayed else 1)
                lines.append("    {")
                lines.append("        int _tk = c3x_db(c, %d, %d);" % (ar_reg, ins.cond))
                if isinstance(tgt, Reg):
                    lines.append("        uint32_t _tg = C3X_I(c, %d);" % tgt.n)
                    te = "_tg"
                else:
                    te = "0x%06Xu" % tgt.a
                if ins.delayed:
                    stats["delayed"] += 1
                    blk_insns += 4
                    for k in (1, 2, 3):
                        sw = img.read(pc + k)
                        if sw is not None:
                            sub = []
                            sl = decode(sw, pc + k)
                            if sl.form in ("branch", "dbranch", "call", "ret", "trap"):
                                if ins.cond != 0 or ins.form == "dbranch":
                                    sub.append("    if (!_tk) { c3x_burn(c, %d); return 0x%06Xu; }" % (blk_insns - 4 + k, pc + k))
                                if sl.form == "call":
                                    sub.append("    if (c3x_cond(c, %d)) c3x_push(c, 0x%06Xu);" % (sl.cond, pc + k + 1))
                            else:
                                emit_nonbranch(sl, sub)
                            lines.extend("        " + s.lstrip() for s in sub)
                else:
                    blk_insns += 1
                lines.append("        c3x_burn(c, %d);" % blk_insns)
                lines.append("        return _tk ? %s : 0x%06Xu;" % (te, fall))
                lines.append("    }")
                break
            if ins.form == "call":
                blk_insns += 1
                lines.append("    c3x_burn(c, %d);" % blk_insns)
                tgt = ins.ops[0]
                te = ("0x%06Xu" % tgt.a) if isinstance(tgt, Addr) else ("C3X_I(c, %d)" % tgt.n)
                if ins.cond == 0:
                    lines.append("    c3x_push(c, 0x%06Xu); return %s;" % (pc + 1, te))
                else:
                    lines.append("    if (c3x_cond(c, %d)) { c3x_push(c, 0x%06Xu); return %s; }\n    return 0x%06Xu;"
                                 % (ins.cond, pc + 1, te, pc + 1))
                break
            if ins.form == "trap":
                blk_insns += 1
                lines.append("    c3x_burn(c, %d);" % blk_insns)
                tn = 0x20 + ins.ops[0].n   # TRAP n uses vector 0x20 + n (MAME: op & 0x3f)
                if ins.cond == 0:
                    lines.append("    return c3x_trap(c, 0x%06Xu, %d);" % (pc + 1, tn))
                else:
                    lines.append("    return c3x_cond(c, %d) ? c3x_trap(c, 0x%06Xu, %d) : 0x%06Xu;"
                                 % (ins.cond, pc + 1, tn, pc + 1))
                break
            if ins.form == "ret":
                blk_insns += 1
                lines.append("    c3x_burn(c, %d);" % blk_insns)
                if ins.mn == "RETS":
                    if ins.cond == 0:
                        lines.append("    return c3x_pop(c);")
                    else:
                        lines.append("    return c3x_cond(c, %d) ? c3x_pop(c) : 0x%06Xu;" % (ins.cond, pc + 1))
                else:  # RETI
                    if ins.cond == 0:
                        lines.append("    { uint32_t _t = c3x_pop(c); C3X_I(c, C3X_ST) |= C3X_GIE; c3x_host_special(c, C3X_ST); return _t; }")
                    else:
                        lines.append("    if (c3x_cond(c, %d)) { uint32_t _t = c3x_pop(c); C3X_I(c, C3X_ST) |= C3X_GIE; c3x_host_special(c, C3X_ST); return _t; }\n    return 0x%06Xu;"
                                     % (ins.cond, pc + 1))
                break
            sub = []
            ok = emit_nonbranch(ins, sub)
            if not ok:
                if blk_insns > 0:
                    lines.append("    c3x_burn(c, %d);" % blk_insns)
                lines.extend(sub)
                break
            lines.extend(sub)
            blk_insns += 1
            if pc in rptb_ends:
                lines.append("    c3x_burn(c, %d);" % blk_insns)
                lines.append("    return 0x%06Xu;" % (pc + 1))
                break
            pc += 1
        lines.append("}")
        return "\n".join(lines)

    os.makedirs(out_dir, exist_ok=True)

    # Header
    hdr = [
        "#ifndef C3X_LIFTED_H",
        "#define C3X_LIFTED_H",
        '#include "c3x_cpu.h"',
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "typedef uint32_t (*c3x_block_fn)(c3x_cpu *c);",
        "typedef struct c3x_dispatch_entry { uint32_t pc; c3x_block_fn fn; } c3x_dispatch_entry;",
        "extern const c3x_dispatch_entry c3x_dispatch_table[];",
        "extern const uint32_t c3x_dispatch_count;",
        "c3x_block_fn c3x_lookup_block(uint32_t pc);",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "#endif",
        "",
    ]
    open(os.path.join(out_dir, "c3x_lifted.h"), "w", encoding="utf-8").write("\n".join(hdr))

    # Sharded chunks
    chunks = [[] for _ in range(num_chunks)]
    for idx, pc in enumerate(block_entries):
        chunks[idx * num_chunks // max(1, len(block_entries))].append(pc)

    c_files = []
    for ci, pcs in enumerate(chunks):
        if not pcs:
            continue
        path = os.path.join(out_dir, "c3x_chunk_%02d.c" % ci)
        c_files.append(path)
        body = ['/* Generated by tools/c3x/lift.py - game-derived, do not commit */',
                '#include "c3x_lifted.h"', ""]
        for pc in pcs:
            body.append(emit_block(pc))
        open(path, "w", encoding="utf-8").write("\n".join(body) + "\n")

    # Dispatcher
    disp_path = os.path.join(out_dir, "c3x_dispatch.c")
    c_files.append(disp_path)
    disp = [
        '/* Generated by tools/c3x/lift.py - game-derived, do not commit */',
        '#include <stddef.h>',
        '#include "c3x_lifted.h"',
        "",
    ]
    for pc in block_entries:
        disp.append("uint32_t c3x_blk_%06X(c3x_cpu *c);" % pc)
    disp.append("")
    disp.append("const c3x_dispatch_entry c3x_dispatch_table[] = {")
    for pc in block_entries:
        disp.append("    { 0x%06Xu, c3x_blk_%06X }," % (pc, pc))
    disp.append("};")
    disp.append("const uint32_t c3x_dispatch_count = %du;" % len(block_entries))
    disp.append("""
c3x_block_fn c3x_lookup_block(uint32_t pc) {
    uint32_t lo = 0, hi = c3x_dispatch_count;
    if (pc >= 0x400000u && pc < 0x440000u) pc -= 0x400000u;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        uint32_t mpc = c3x_dispatch_table[mid].pc;
        if (mpc == pc) return c3x_dispatch_table[mid].fn;
        if (mpc < pc) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}
""")
    open(disp_path, "w", encoding="utf-8").write("\n".join(disp))

    rep = [
        "code_words: %d" % len(code_set),
        "blocks: %d" % stats["blocks"],
        "insns_emitted: %d" % stats["insns"],
        "rptb_ends: %d" % stats["rptb_ends"],
        "rpts_loops: %d" % stats["rpts"],
        "delayed_branches: %d" % stats["delayed"],
        "illegal_words: %d" % stats["illegal"],
        "c_files: %d" % len(c_files),
    ]
    open(os.path.join(out_dir, "lift_report.txt"), "w", encoding="utf-8").write("\n".join(rep) + "\n")
    print("\n".join(rep))
    return c_files


def compile_files(c_files, runtime_dir: str, out_dir: str, jobs: int, opt: str):
    obj_dir = os.path.join(out_dir, "obj")
    os.makedirs(obj_dir, exist_ok=True)
    t0 = time.time()

    def build_one(cf):
        base = os.path.splitext(os.path.basename(cf))[0]
        obj = os.path.join(obj_dir, base + ".o")
        cmd = ["gcc", opt, "-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter",
               "-I" + runtime_dir, "-I" + out_dir, "-c", cf, "-o", obj]
        r = subprocess.run(cmd, capture_output=True, text=True)
        return cf, r.returncode, r.stderr

    errs = []
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for cf, rc, err in ex.map(build_one, c_files):
            if rc != 0 or err.strip():
                errs.append((cf, rc, err.strip()))
    dt = time.time() - t0
    fails = [e for e in errs if e[1] != 0]
    warns = [e for e in errs if e[1] == 0]
    print("compiled %d files (%s) in %.1fs: %d errors, %d with warnings" % (
        len(c_files), opt, dt, len(fails), len(warns)))
    for cf, rc, err in errs[:6]:
        print("---", os.path.basename(cf), "rc=%d ---\n%s" % (rc, err[:800]))
    return len(fails)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("functions_dir")
    ap.add_argument("out_dir")
    ap.add_argument("--chunks", type=int, default=32)
    ap.add_argument("--compile", action="store_true")
    ap.add_argument("--opt", default="-O2")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    a = ap.parse_args()

    t0 = time.time()
    img = Image(a.image)
    c_files = lift_all(img, a.functions_dir, a.out_dir, a.chunks)
    print("lifted in %.2fs -> %s" % (time.time() - t0, a.out_dir))
    if a.compile:
        repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
        runtime_dir = os.path.join(repo_root, "runtime")
        sys.exit(compile_files(c_files, runtime_dir, a.out_dir, a.jobs, a.opt))


if __name__ == "__main__":
    main()
