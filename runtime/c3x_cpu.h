/*
 * c3x_cpu.h - TMS320C32 CPU state, addressing modes, conditions and integer ops
 * for lifted code (killersheaven).
 *
 * Lifted blocks keep the whole CPU in one c3x_cpu struct and call these helpers,
 * so results and ST flags match the chip bit for bit. Nothing here runs MAME:
 * the semantics follow TI's TMS320C3x User's Guide (SPRU031), and the flag rules
 * are a C port of MAME's core, src/devices/cpu/tms320c3x/320c3x_ops.ipp at commit
 * a73f65ad9f576c5cf33709c2ce78edafa25f0491, BSD-3-Clause, copyright-holders:
 * Aaron Giles (see LICENSE-MAME.txt). tools/c3x/int_test checks this file against
 * MAME's own macros at build time.
 *
 * Differences from MAME, on purpose:
 *  - bit-reversed addressing (*ARn++(IR0)B, mode 25) is implemented per SPRU031;
 *    MAME stops with "unimplemented".
 */
#ifndef C3X_CPU_H
#define C3X_CPU_H

#include <stdint.h>
#include "c3x_float.h"

#ifdef __cplusplus
extern "C" {
#endif

/* register numbers, as encoded in instructions */
enum {
    C3X_R0 = 0, C3X_AR0 = 8, C3X_DP = 16, C3X_IR0 = 17, C3X_IR1 = 18, C3X_BK = 19,
    C3X_SP = 20, C3X_ST = 21, C3X_IE = 22, C3X_IF = 23, C3X_IOF = 24, C3X_RS = 25,
    C3X_RE = 26, C3X_RC = 27
};
/* ST bits beyond the arithmetic flags in c3x_float.h */
enum { C3X_RM = 0x0100, C3X_CF = 0x0400, C3X_CE = 0x0800, C3X_CC = 0x1000, C3X_GIE = 0x2000 };

typedef struct c3x_cpu {
    c3x_reg r[28];      /* r[n].man is the 32-bit register; R0-R7 also use .exp */
    uint32_t pc;
    int32_t icount;     /* remaining cycles in host_run slice */
    uint32_t bkmask;    /* derived from BK for circular addressing */
    uint8_t idling;     /* set by IDLE/IDLE2, cleared on IRQ */
    uint8_t lopower;    /* set by LOPOWER, cleared by MAXSPEED */
    void *host;         /* the board model */
} c3x_cpu;

static inline void c3x_burn(c3x_cpu *c, int n) { c->icount -= n * (c->lopower ? 16 : 1); }

#define C3X_I(c, n) ((c)->r[n].man)
#define C3X_STP(c) (&(c)->r[C3X_ST].man)

/* the board model provides these */
uint32_t c3x_host_read(c3x_cpu *c, uint32_t addr);
void c3x_host_write(c3x_cpu *c, uint32_t addr, uint32_t data);
void c3x_host_special(c3x_cpu *c, int reg);     /* after a write to ST, IE, IF or IOF */

/* ---- special registers --------------------------------------------------- */
static inline void c3x_update_special(c3x_cpu *c, int dreg) {
    if (dreg == C3X_BK) {
        uint32_t t = C3X_I(c, C3X_BK);
        c->bkmask = t;
        while (t >>= 1) c->bkmask |= t;
    } else if (dreg == C3X_ST || dreg == C3X_IE || dreg == C3X_IF || dreg == C3X_IOF) {
        c3x_host_special(c, dreg);
    }
}
/* plain register write (no flags), as LDI to a non-R register or POP does */
static inline void c3x_set_reg(c3x_cpu *c, int dreg, uint32_t v) {
    C3X_I(c, dreg) = v;
    if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}

/* ---- conditions (SPRU031 table 13-14; condition 0 is unconditional) ------ */
static inline int c3x_cond(const c3x_cpu *c, int which) {
    uint32_t st = C3X_I(c, C3X_ST);
    int C = st & 1, V = (st >> 1) & 1, Z = (st >> 2) & 1, N = (st >> 3) & 1;
    int UF = (st >> 4) & 1, LV = (st >> 5) & 1, LUF = (st >> 6) & 1;
    switch (which & 31) {
    case 0: return 1;
    case 1: return C;            case 2: return C | Z;
    case 3: return !C && !Z;     case 4: return !C;
    case 5: return Z;            case 6: return !Z;
    case 7: return N;            case 8: return N | Z;
    case 9: return !N && !Z;     case 10: return !N;
    case 12: return !V;          case 13: return V;
    case 14: return !UF;         case 15: return UF;
    case 16: return !LV;         case 17: return LV;
    case 18: return !LUF;        case 19: return LUF;
    case 20: return Z | UF;
    default: return 0;
    }
}

/* ---- indirect addressing --------------------------------------------------
 * c3x_ea(c, mode, ar, disp) returns the effective address and applies the
 * AR update. disp is the 8-bit displacement (general forms) or 1 (3-operand
 * and parallel forms). c3x_ea_def computes the address and the new AR value
 * without writing it (the first operand of a parallel instruction, whose AR
 * update the chip applies after the second operand). */
static inline uint32_t c3x_circ(c3x_cpu *c, uint32_t cur, uint32_t step, int sub) {
    /* as MAME: the add case compares unsigned against BK, the subtract case tests the sign */
    uint32_t bk = C3X_I(c, C3X_BK), t;
    if (!sub) { t = (cur & c->bkmask) + step; if (t >= bk) t -= bk; }
    else { t = (cur & c->bkmask) - step; if ((int32_t)t < 0) t += bk; }
    return (cur & ~c->bkmask) | (t & c->bkmask);
}
static inline uint32_t c3x_bitrev_add(uint32_t a, uint32_t b) {
    /* add with carries propagating towards bit 0 (SPRU031 bit-reversed addressing) */
    uint32_t ra = 0, rb = 0, r;
    int i;
    for (i = 0; i < 32; i++) { ra |= ((a >> i) & 1) << (31 - i); rb |= ((b >> i) & 1) << (31 - i); }
    r = ra + rb;
    a = 0;
    for (i = 0; i < 32; i++) a |= ((r >> i) & 1) << (31 - i);
    return a;
}
/* address and new AR value for one mode; *newar = current value if no update */
static inline uint32_t c3x_ea_calc(c3x_cpu *c, int mode, int ar, uint32_t disp, uint32_t *newar) {
    uint32_t a = C3X_I(c, C3X_AR0 + ar);
    uint32_t ir0 = C3X_I(c, C3X_IR0), ir1 = C3X_I(c, C3X_IR1), d;
    *newar = a;
    if (mode < 24) {
        d = mode < 8 ? disp : (mode < 16 ? ir0 : ir1);
        switch (mode & 7) {
        case 0: return a + d;
        case 1: return a - d;
        case 2: *newar = a + d; return a + d;
        case 3: *newar = a - d; return a - d;
        case 4: *newar = a + d; return a;
        case 5: *newar = a - d; return a;
        case 6: *newar = c3x_circ(c, a, d, 0); return a;
        case 7: *newar = c3x_circ(c, a, d, 1); return a;
        }
    }
    if (mode == 24) return a;
    if (mode == 25) { *newar = c3x_bitrev_add(a, ir0); return a; }
    return 0;   /* illegal modes: the decoder flags these; lifted code never uses them */
}
static inline int c3x_mode_modifies(int mode) {
    return (mode < 24 && (mode & 7) >= 2) || mode == 25;
}
static inline uint32_t c3x_ea(c3x_cpu *c, int mode, int ar, uint32_t disp) {
    uint32_t n, ea = c3x_ea_calc(c, mode, ar, disp, &n);
    C3X_I(c, C3X_AR0 + ar) = n;
    return ea;
}

/* ---- integer ops (MAME's macros; dreg < 8 sets flags, BK and up update specials) */
#define C3X_OVM(c) (C3X_I(c, C3X_ST) & C3X_OVM)
#define C3X_OVF_ADD(a, b, r) ((int32_t)(((a) ^ (r)) & ((b) ^ (r))) < 0)
#define C3X_OVF_SUB(a, b, r) ((int32_t)(((a) ^ (b)) & ((a) ^ (r))) < 0)

static inline void c3x_or_v_add(uint32_t *st, uint32_t a, uint32_t b, uint32_t r) {
    uint32_t t = (((a ^ r) & (b ^ r)) >> 30) & C3X_V; *st |= t | (t << 4);
}
static inline void c3x_or_v_sub(uint32_t *st, uint32_t a, uint32_t b, uint32_t r) {
    uint32_t t = (((a ^ b) & (a ^ r)) >> 30) & C3X_V; *st |= t | (t << 4);
}
#define C3X_NZVUF (C3X_N | C3X_Z | C3X_V | C3X_UF)
#define C3X_NZCVUF (C3X_N | C3X_Z | C3X_V | C3X_C | C3X_UF)

static inline void c3x_logic(c3x_cpu *c, int dreg, uint32_t res) {  /* AND, ANDN, OR, XOR, NOT, LDI */
    C3X_I(c, dreg) = res;
    if (dreg < 8) { C3X_CLR(C3X_STP(c), C3X_NZVUF); c3x_or_nz(C3X_STP(c), res); }
    else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_ldi(c3x_cpu *c, int dreg, uint32_t v) { c3x_logic(c, dreg, v); }

static inline void c3x_addi(c3x_cpu *c, int dreg, uint32_t a, uint32_t b) {
    uint32_t r = a + b;
    C3X_I(c, dreg) = (!C3X_OVM(c) || !C3X_OVF_ADD(a, b, r)) ? r : (((int32_t)a < 0) ? 0x80000000u : 0x7fffffffu);
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZCVUF);
        *st |= (a > r);
        c3x_or_v_add(st, a, b, r);
        c3x_or_nz(st, r);
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_addc(c3x_cpu *c, int dreg, uint32_t a, uint32_t b) {
    uint32_t cin = C3X_I(c, C3X_ST) & C3X_C;
    uint32_t r = a + b + cin;
    C3X_I(c, dreg) = (!C3X_OVM(c) || !C3X_OVF_ADD(a, b, r)) ? r : (((int32_t)a < 0) ? 0x80000000u : 0x7fffffffu);
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZCVUF);
        *st |= ((uint64_t)a + b + cin) > 0xffffffffu;
        c3x_or_v_add(st, a, b, r);
        c3x_or_nz(st, r);
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_subi(c3x_cpu *c, int dreg, uint32_t a, uint32_t b) {   /* a - b */
    uint32_t r = a - b;
    C3X_I(c, dreg) = (!C3X_OVM(c) || !C3X_OVF_SUB(a, b, r)) ? r : (((int32_t)a < 0) ? 0x80000000u : 0x7fffffffu);
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZCVUF);
        *st |= (b > a);
        c3x_or_v_sub(st, a, b, r);
        c3x_or_nz(st, r);
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_subb(c3x_cpu *c, int dreg, uint32_t a, uint32_t b) {   /* a - b - C */
    uint32_t cin = C3X_I(c, C3X_ST) & C3X_C;
    uint32_t r = a - b - cin;
    C3X_I(c, dreg) = (!C3X_OVM(c) || !C3X_OVF_SUB(a, b, r)) ? r : (((int32_t)a < 0) ? 0x80000000u : 0x7fffffffu);
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZCVUF);
        *st |= ((int64_t)a - (int64_t)b - (int64_t)cin) < 0;
        c3x_or_v_sub(st, a, b, r);
        c3x_or_nz(st, r);
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_cmpi(c3x_cpu *c, uint32_t a, uint32_t b) {             /* flags of a - b */
    uint32_t r = a - b, *st = C3X_STP(c);
    C3X_CLR(st, C3X_NZCVUF);
    *st |= (b > a);
    c3x_or_v_sub(st, a, b, r);
    c3x_or_nz(st, r);
}
static inline void c3x_tstb(c3x_cpu *c, uint32_t a, uint32_t b) {
    uint32_t *st = C3X_STP(c);
    C3X_CLR(st, C3X_NZVUF);
    c3x_or_nz(st, a & b);
}
static inline void c3x_absi(c3x_cpu *c, int dreg, uint32_t s) {
    uint32_t r = ((int32_t)s < 0) ? (0u - s) : s;
    C3X_I(c, dreg) = (!C3X_OVM(c) || r != 0x80000000u) ? r : 0x7fffffffu;
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZVUF);
        c3x_or_nz(st, r);
        if (r == 0x80000000u) *st |= C3X_V | C3X_LV;
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
/* NEGI/NEGB saturate by the sign of the source under OVM, as MAME does */
static inline void c3x_negx(c3x_cpu *c, int dreg, uint32_t s, int borrow) {
    uint32_t cin = borrow ? (C3X_I(c, C3X_ST) & C3X_C) : 0;
    uint32_t r = 0u - s - cin;
    C3X_I(c, dreg) = (!C3X_OVM(c) || !C3X_OVF_SUB(0u, s, r)) ? r : (((int32_t)s < 0) ? 0x80000000u : 0x7fffffffu);
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZCVUF);
        *st |= borrow ? ((int64_t)0 - (int64_t)s - (int64_t)cin) < 0 : (s > 0);
        c3x_or_v_sub(st, 0u, s, r);
        c3x_or_nz(st, r);
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_negi(c3x_cpu *c, int dreg, uint32_t s) { c3x_negx(c, dreg, s, 0); }
static inline void c3x_negb(c3x_cpu *c, int dreg, uint32_t s) { c3x_negx(c, dreg, s, 1); }
static inline void c3x_mpyi(c3x_cpu *c, int dreg, uint32_t a, uint32_t b) {
    int64_t r = (int64_t)((int32_t)(a << 8) >> 8) * (int64_t)((int32_t)(b << 8) >> 8);
    int ovf = r < -(int64_t)0x80000000 || r > (int64_t)0x7fffffff;
    C3X_I(c, dreg) = (!C3X_OVM(c) || !ovf) ? (uint32_t)r : (r < 0 ? 0x80000000u : 0x7fffffffu);
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZVUF);
        c3x_or_nz(st, (uint32_t)r);
        if (ovf) *st |= C3X_V | C3X_LV;
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline int32_t c3x_count7(uint32_t count) { return (int32_t)(count << 25) >> 25; }
static inline void c3x_shift(c3x_cpu *c, int dreg, uint32_t s, uint32_t count, int arith) {
    int32_t n = c3x_count7(count);
    uint32_t r;
    if (n < 0) r = arith ? (uint32_t)((int32_t)s >> (n >= -31 ? -n : 31)) : (n >= -31 ? s >> -n : 0);
    else r = n <= 31 ? s << n : 0;
    C3X_I(c, dreg) = r;
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZCVUF);
        c3x_or_nz(st, r);
        if (n < 0) {
            if (n >= -32) *st |= (arith ? (uint32_t)((int32_t)s >> (-n - 1)) : (s >> (-n - 1))) & 1;
            else if (arith) *st |= (s >> 31) & 1;
        } else if (n > 0 && n <= 32) {
            *st |= (s << (n - 1)) >> 31;
        }
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_ash(c3x_cpu *c, int dreg, uint32_t s, uint32_t n) { c3x_shift(c, dreg, s, n, 1); }
static inline void c3x_lsh(c3x_cpu *c, int dreg, uint32_t s, uint32_t n) { c3x_shift(c, dreg, s, n, 0); }
static inline void c3x_rot(c3x_cpu *c, int dreg, int left, int thru_carry) {
    uint32_t v = C3X_I(c, dreg), cin = C3X_I(c, C3X_ST) & C3X_C, newc, r;
    if (left) { newc = v >> 31; r = (v << 1) | (thru_carry ? cin : newc); }
    else { newc = v & 1; r = (v >> 1) | ((thru_carry ? cin : newc) << 31); }
    C3X_I(c, dreg) = r;
    if (dreg < 8) {
        uint32_t *st = C3X_STP(c);
        C3X_CLR(st, C3X_NZCVUF);
        c3x_or_nz(st, r);
        *st |= newc;
    } else if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}
static inline void c3x_subc(c3x_cpu *c, int dreg, uint32_t s) {
    uint32_t d = C3X_I(c, dreg);
    C3X_I(c, dreg) = d >= s ? ((d - s) << 1) | 1 : d << 1;
    if (dreg >= C3X_BK) c3x_update_special(c, dreg);
}

/* ---- stack (SP pre-increments on push, post-decrements on pop) ----------- */
static inline void c3x_push(c3x_cpu *c, uint32_t v) { c3x_host_write(c, ++C3X_I(c, C3X_SP), v); }
static inline uint32_t c3x_pop(c3x_cpu *c) { return c3x_host_read(c, C3X_I(c, C3X_SP)--); }
static inline void c3x_pushf(c3x_cpu *c, int sreg) { c3x_push(c, c3x_to_long(&c->r[sreg & 7])); }
static inline void c3x_popf(c3x_cpu *c, int dreg) {
    uint32_t v = c3x_pop(c);
    dreg &= 7;
    c3x_from_long(&c->r[dreg], v);
    C3X_CLR(C3X_STP(c), C3X_NZVUF);
    c3x_or_nzf(C3X_STP(c), &c->r[dreg]);
}

/* ---- floating-point ops on c3x_cpu (MAME 320c3x_ops.ipp semantics) ------- */
static inline c3x_reg c3x_reg_long(uint32_t v) {
    c3x_reg r;
    c3x_from_long(&r, v);
    return r;
}
static inline c3x_reg c3x_reg_short(uint16_t v) {
    c3x_reg r;
    c3x_from_short(&r, v);
    return r;
}
static inline void c3x_ldf(c3x_cpu *c, int dreg, c3x_reg v) {
    dreg &= 7;
    c->r[dreg] = v;
    C3X_CLR(C3X_STP(c), C3X_NZVUF);
    c3x_or_nzf(C3X_STP(c), &c->r[dreg]);
}
static inline void c3x_lde(c3x_cpu *c, int dreg, c3x_reg v) {
    dreg &= 7;
    c->r[dreg].exp = v.exp;
    if (c->r[dreg].exp == -128) c->r[dreg].man = 0;
}
static inline void c3x_ldm(c3x_cpu *c, int dreg, uint32_t man) {
    c->r[dreg & 7].man = man;
}
static inline void c3x_absf(c3x_cpu *c, int dreg, c3x_reg s) {
    int32_t man = (int32_t)s.man;
    int8_t fexp = s.exp;
    uint32_t *st = C3X_STP(c);
    dreg &= 7;
    C3X_CLR(st, C3X_NZVUF);
    c->r[dreg] = s;
    if (fexp == -128) {
        c->r[dreg].man = 0;
    } else if (man < 0) {
        if (man != (int32_t)0x80000000u) {
            c->r[dreg].man = 0u - (uint32_t)man;
        } else if (fexp == 127) {
            *st |= C3X_V | C3X_LV;
            c->r[dreg].man = 0x7fffffffu;
        } else {
            c->r[dreg].exp = (int8_t)(fexp + 1);
            c->r[dreg].man = 0;
        }
    }
    c3x_or_nzf(st, &c->r[dreg]);
}
static inline void c3x_cmpf(c3x_cpu *c, c3x_reg a, c3x_reg b) {
    c3x_reg tmp;
    c3x_subf(&tmp, a, b, C3X_STP(c));
}
static inline void c3x_addf_op(c3x_cpu *c, int dreg, c3x_reg a, c3x_reg b) {
    c3x_addf(&c->r[dreg & 7], a, b, C3X_STP(c));
}
static inline void c3x_subf_op(c3x_cpu *c, int dreg, c3x_reg a, c3x_reg b) {
    c3x_subf(&c->r[dreg & 7], a, b, C3X_STP(c));
}
static inline void c3x_mpyf_op(c3x_cpu *c, int dreg, c3x_reg a, c3x_reg b) {
    c3x_mpyf(&c->r[dreg & 31], a, b, C3X_STP(c));
}
static inline void c3x_negf_op(c3x_cpu *c, int dreg, c3x_reg s) {
    c3x_negf(&c->r[dreg & 7], &s, C3X_STP(c));
}
static inline void c3x_norm_op(c3x_cpu *c, int dreg, c3x_reg s) {
    c3x_norm(&c->r[dreg & 7], s, C3X_STP(c));
}
static inline void c3x_rnd_op(c3x_cpu *c, int dreg, c3x_reg s) {
    dreg &= 7;
    c->r[dreg] = s;
    c3x_rnd(&c->r[dreg], C3X_STP(c));
}
static inline void c3x_fix(c3x_cpu *c, int dreg, c3x_reg s) {
    c3x_float2int(&s, C3X_STP(c), dreg < 8);
    C3X_I(c, dreg) = s.man;
}
static inline void c3x_fix_par(c3x_cpu *c, int dreg, uint32_t w) {
    dreg &= 7;
    c3x_from_long(&c->r[dreg], w);
    c3x_float2int(&c->r[dreg], C3X_STP(c), 1);
}
static inline void c3x_float(c3x_cpu *c, int dreg, uint32_t s) {
    dreg &= 7;
    c->r[dreg].man = s;
    c3x_int2float(&c->r[dreg], C3X_STP(c));
}

/* ---- parallel MPY || ADD/SUB (float and integer; MAME flag rules) -------- */
static inline void c3x_mpyaddf(c3x_cpu *c, int d1, c3x_reg ma, c3x_reg mb, int d2, c3x_reg aa, c3x_reg ab) {
    c3x_reg tmp;
    c3x_mpyf(&tmp, ma, mb, C3X_STP(c));
    c3x_addf(&c->r[d2], aa, ab, C3X_STP(c));
    c->r[d1] = tmp;
}
static inline void c3x_mpysubf(c3x_cpu *c, int d1, c3x_reg ma, c3x_reg mb, int d2, c3x_reg aa, c3x_reg ab) {
    c3x_reg tmp;
    c3x_mpyf(&tmp, ma, mb, C3X_STP(c));
    c3x_subf(&c->r[d2], aa, ab, C3X_STP(c));
    c->r[d1] = tmp;
}
static inline void c3x_mpyaddi(c3x_cpu *c, int d1, uint32_t ma, uint32_t mb, int d2, uint32_t aa, uint32_t ab) {
    int64_t mres = (int64_t)((int32_t)(ma << 8) >> 8) * (int64_t)((int32_t)(mb << 8) >> 8);
    uint32_t ares = aa + ab;
    C3X_CLR(C3X_STP(c), C3X_NZVUF);
    if (C3X_OVM(c)) {
        if (mres < -(int64_t)0x80000000) mres = -(int64_t)0x80000000;
        else if (mres > (int64_t)0x7fffffff) mres = (int64_t)0x7fffffff;
        if (C3X_OVF_ADD(aa, ab, ares)) ares = ((int32_t)aa < 0) ? 0x80000000u : 0x7fffffffu;
    }
    C3X_I(c, d1) = (uint32_t)mres;
    C3X_I(c, d2) = ares;
}
static inline void c3x_mpysubi(c3x_cpu *c, int d1, uint32_t ma, uint32_t mb, int d2, uint32_t aa, uint32_t ab) {
    int64_t mres = (int64_t)((int32_t)(ma << 8) >> 8) * (int64_t)((int32_t)(mb << 8) >> 8);
    uint32_t ares = aa - ab;
    C3X_CLR(C3X_STP(c), C3X_NZVUF);
    if (C3X_OVM(c)) {
        if (mres < -(int64_t)0x80000000) mres = -(int64_t)0x80000000;
        else if (mres > (int64_t)0x7fffffff) mres = (int64_t)0x7fffffff;
        if (C3X_OVF_SUB(aa, ab, ares)) ares = ((int32_t)aa < 0) ? 0x80000000u : 0x7fffffffu;
    }
    C3X_I(c, d1) = (uint32_t)mres;
    C3X_I(c, d2) = ares;
}

/* ---- control-flow and misc helpers --------------------------------------- */
static inline int c3x_db(c3x_cpu *c, int ar_reg, int cond) {
    uint32_t v = C3X_I(c, ar_reg);
    uint32_t res = (v - 1u) & 0x00ffffffu;
    C3X_I(c, ar_reg) = res | (v & 0xff000000u);
    return c3x_cond(c, cond) && !(res & 0x00800000u);
}
static inline uint32_t c3x_trap(c3x_cpu *c, uint32_t ret_pc, int trapnum) {
    c3x_push(c, ret_pc);
    C3X_I(c, C3X_ST) &= ~C3X_GIE;
    c3x_host_special(c, C3X_ST);
    return c3x_host_read(c, ((C3X_I(c, C3X_IF) >> 16) << 8) + (uint32_t)(trapnum & 0x3f));
}
static inline void c3x_idle(c3x_cpu *c) {
    c->idling = 1;
    C3X_I(c, C3X_ST) |= C3X_GIE;
    c3x_host_special(c, C3X_ST);
}
static inline void c3x_maxspeed(c3x_cpu *c, int lopower) { c->lopower = (uint8_t)(lopower & 1); }
static inline void c3x_iack(c3x_cpu *c, uint32_t addr) { (void)c3x_host_read(c, addr); }
static inline void c3x_sigi(c3x_cpu *c) { (void)c; }

#ifdef __cplusplus
}
#endif
#endif
