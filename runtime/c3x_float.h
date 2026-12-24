/*
 * c3x_float.h - TMS320C3x floating point for lifted code (killersheaven).
 *
 * The C3x keeps floats in a 40-bit register: an 8-bit two's-complement exponent and a
 * 32-bit mantissa in 1.31 form whose top bit is the sign (the leading 1 is implied).
 * Exponent -128 means zero. Memory holds the short 32-bit form: exponent in bits 31-24,
 * mantissa bits 31-8 in bits 23-0. None of this is IEEE, so lifted code calls these
 * helpers instead of using host floats, which keeps results and flags bit-exact.
 *
 * The arithmetic is a C port of the integer (USE_FP 0) paths of MAME's TMS320C3x core,
 * src/devices/cpu/tms320c3x/320c3x_ops.ipp at commit a73f65ad9f576c5cf33709c2ce78edafa25f0491,
 * BSD-3-Clause, copyright-holders: Aaron Giles. See LICENSE-MAME.txt next to this file.
 * tools/c3x/float_test checks this file against MAME's own functions.
 */
#ifndef C3X_FLOAT_H
#define C3X_FLOAT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* status register flag bits (ST) */
enum {
    C3X_C = 0x0001, C3X_V = 0x0002, C3X_Z = 0x0004, C3X_N = 0x0008,
    C3X_UF = 0x0010, C3X_LV = 0x0020, C3X_LUF = 0x0040, C3X_OVM = 0x0080
};

typedef struct c3x_reg {
    uint32_t man;   /* low 32 bits: integer value, or the float mantissa */
    int8_t exp;     /* bits 39-32: float exponent */
} c3x_reg;

static inline int c3x_clz32(uint32_t v) {
    int n = 0;
    if (!v) return 32;
    while (!(v & 0x80000000u)) { v <<= 1; n++; }
    return n;
}
static inline int c3x_clo32(uint32_t v) { return c3x_clz32(~v); }

static inline void c3x_or_nzf(uint32_t *st, const c3x_reg *r) {
    *st |= (((uint32_t)((int32_t)r->man >> 28)) & C3X_N) | ((r->exp == -128) << 2);
}
static inline void c3x_or_nuf(uint32_t *st, const c3x_reg *r) {
    uint32_t t = (uint32_t)(r->exp == -128) << 4;
    *st |= (((uint32_t)((int32_t)r->man >> 28)) & C3X_N) | t | (t << 2);
}
static inline void c3x_or_nz(uint32_t *st, uint32_t v) {
    *st |= ((v >> 28) & C3X_N) | ((v == 0) << 2);
}
#define C3X_CLR(st, f) (*(st) &= ~(uint32_t)(f))

/* memory <-> register forms (LDF/STF; LDF immediate takes the 16-bit short form) */
static inline void c3x_from_long(c3x_reg *r, uint32_t v) {
    r->man = v << 8;
    r->exp = (int8_t)((int32_t)v >> 24);
}
static inline uint32_t c3x_to_long(const c3x_reg *r) {
    return ((uint32_t)(uint8_t)r->exp << 24) | (r->man >> 8);
}
static inline void c3x_from_short(c3x_reg *r, uint16_t v) {
    if (v == 0x8000) { r->man = 0; r->exp = -128; }
    else { r->man = (uint32_t)v << 20; r->exp = (int8_t)((int16_t)v >> 12); }
}

/* FLOAT */
static inline void c3x_int2float(c3x_reg *r, uint32_t *st) {
    uint32_t man = r->man;
    int exp, cnt;
    C3X_CLR(st, C3X_N | C3X_Z | C3X_V | C3X_UF);
    if (man == 0) { man = 0x80000000u; exp = -128; }
    else if (man == 0xffffffffu) { man = 0; exp = -1; }
    else if ((int32_t)man > 0) { cnt = c3x_clz32(man); man <<= cnt; exp = 31 - cnt; }
    else { cnt = c3x_clo32(man); man <<= cnt; exp = 31 - cnt; }
    r->man = man ^ 0x80000000u;
    r->exp = (int8_t)exp;
    c3x_or_nzf(st, r);
}

/* FIX (setflags = 1) and the conversions inside other ops (setflags = 0) */
static inline void c3x_float2int(c3x_reg *r, uint32_t *st, int setflags) {
    int32_t man = (int32_t)r->man;
    int shift = 31 - r->exp;
    if (setflags) C3X_CLR(st, C3X_N | C3X_Z | C3X_V | C3X_UF);
    if (shift <= 0) {
        r->man = (man >= 0) ? 0x7fffffffu : 0x80000000u;
        if (setflags) *st |= C3X_V | C3X_LV;
    } else if (shift > 31) {
        r->man = (uint32_t)(man >> 31);
    } else {
        r->man = (uint32_t)(man >> shift) ^ (1u << (31 - shift));
    }
    if (setflags) c3x_or_nz(st, r->man);
}

/* NEGF */
static inline void c3x_negf(c3x_reg *dst, const c3x_reg *src, uint32_t *st) {
    int32_t man = (int32_t)src->man;
    int8_t sexp = src->exp;
    C3X_CLR(st, C3X_N | C3X_Z | C3X_V | C3X_UF);
    if (sexp == -128) { dst->man = 0; dst->exp = -128; }
    else if ((man & 0x7fffffff) != 0) { dst->man = (uint32_t)-(int64_t)man; dst->exp = sexp; }
    else {
        dst->man = (uint32_t)man ^ 0x80000000u;
        dst->exp = (int8_t)(man == 0 ? sexp - 1 : sexp + 1);
    }
    c3x_or_nzf(st, dst);
}

/* shared tail of ADDF/SUBF: normalise, saturate, store */
static inline void c3x_addsub_finish(c3x_reg *dst, int64_t man, int exp, uint32_t *st, int is_sub) {
    int cnt;
    if (man == 0 || exp == -128) { exp = -128; man = 0x80000000; }
    else if (man >= (int64_t)0x100000000LL || man < (int64_t)(int64_t)0xffffffff00000000ULL) { man >>= 1; exp++; }
    else if (man < (int64_t)0x80000000LL && man >= (int64_t)0xffffffff80000000ULL) {
        if (man > 0) { cnt = c3x_clz32((uint32_t)man); man <<= cnt; exp -= cnt; }
        else { cnt = c3x_clo32((uint32_t)man); man <<= cnt; exp -= cnt; }
    }
    if (exp <= -128) {
        if (!is_sub || man != 0 || exp < -128) *st |= C3X_UF | C3X_LUF;
        man = 0x80000000; exp = -128;
    } else if (exp > 127) {
        man = (man < 0) ? 0x00000000 : 0xffffffff;
        exp = 127;
        *st |= C3X_V | C3X_LV;
    }
    dst->man = (uint32_t)man ^ 0x80000000u;
    dst->exp = (int8_t)exp;
    c3x_or_nzf(st, dst);
}

/* ADDF: dst = a + b */
static inline void c3x_addf(c3x_reg *dst, c3x_reg a, c3x_reg b, uint32_t *st) {
    int64_t m1, m2;
    int exp, cnt;
    C3X_CLR(st, C3X_N | C3X_Z | C3X_V | C3X_UF);
    if (a.exp == -128) { *dst = b; c3x_or_nzf(st, dst); return; }
    if (b.exp == -128) { *dst = a; c3x_or_nzf(st, dst); return; }
    m1 = (int64_t)(int32_t)a.man ^ 0x80000000LL;
    m2 = (int64_t)(int32_t)b.man ^ 0x80000000LL;
    if (a.exp > b.exp) {
        exp = a.exp; cnt = exp - b.exp;
        if (cnt >= 32) { *dst = a; c3x_or_nzf(st, dst); return; }
        m2 >>= cnt;
    } else {
        exp = b.exp; cnt = exp - a.exp;
        if (cnt >= 32) { *dst = b; c3x_or_nzf(st, dst); return; }
        m1 >>= cnt;
    }
    c3x_addsub_finish(dst, m1 + m2, exp, st, 0);
}

/* SUBF: dst = a - b */
static inline void c3x_subf(c3x_reg *dst, c3x_reg a, c3x_reg b, uint32_t *st) {
    int64_t m1, m2;
    int exp, cnt;
    C3X_CLR(st, C3X_N | C3X_Z | C3X_V | C3X_UF);
    if (b.exp == -128) { *dst = a; c3x_or_nzf(st, dst); return; }
    m1 = (int64_t)(int32_t)a.man ^ 0x80000000LL;
    m2 = (int64_t)(int32_t)b.man ^ 0x80000000LL;
    if (a.exp > b.exp) {
        exp = a.exp; cnt = exp - b.exp;
        if (cnt >= 32) { *dst = a; c3x_or_nzf(st, dst); return; }
        m2 >>= cnt;
    } else {
        exp = b.exp; cnt = exp - a.exp;
        if (cnt >= 32) { c3x_negf(dst, &b, st); return; }
        m1 >>= cnt;
    }
    c3x_addsub_finish(dst, m1 - m2, exp, st, 1);
}

/* MPYF: dst = a * b (24-bit mantissas, like the hardware) */
static inline void c3x_mpyf(c3x_reg *dst, c3x_reg a, c3x_reg b, uint32_t *st) {
    int32_t m1, m2;
    int64_t man;
    int exp;
    C3X_CLR(st, C3X_N | C3X_Z | C3X_V | C3X_UF);
    if (a.exp == -128 || b.exp == -128) {
        dst->man = 0; dst->exp = -128; c3x_or_nzf(st, dst); return;
    }
    m1 = ((int32_t)a.man >> 8) ^ 0x800000;
    m2 = ((int32_t)b.man >> 8) ^ 0x800000;
    man = (int64_t)m1 * (int64_t)m2;
    exp = a.exp + b.exp;
    man >>= 46 - 31;
    if (man == 0) { exp = -128; man = 0x80000000; }
    else if (man >= (int64_t)0x100000000LL) {
        man >>= 1; exp++;
        if (man >= (int64_t)0x100000000LL) { man >>= 1; exp++; }
    } else if (man < (int64_t)0xffffffff00000000ULL) { man >>= 1; exp++; }
    if (exp <= -128) { man = 0x80000000; exp = -128; *st |= C3X_UF | C3X_LUF; }
    else if (exp > 127) { man = (man < 0) ? 0x00000000 : 0xffffffff; exp = 127; *st |= C3X_V | C3X_LV; }
    dst->man = (uint32_t)man ^ 0x80000000u;
    dst->exp = (int8_t)exp;
    c3x_or_nzf(st, dst);
}

/* NORM. Follows MAME exactly, including two quirks of its code (hardware not checked):
 * - zero input (exponent -128 or mantissa 0): MAME sets dst to 0 and then overwrites it
 *   with the source, so the result is the input unchanged (UF set if the mantissa was not 0);
 * - mantissa 0xFFFFFFFF: MAME shifts a 32-bit value by 32 (undefined in C); the x64 GCC
 *   build used by float_test gives mantissa 0, which is what this does. */
static inline void c3x_norm(c3x_reg *dst, c3x_reg src, uint32_t *st) {
    int32_t man = (int32_t)src.man;
    int exp = src.exp, cnt;
    C3X_CLR(st, C3X_N | C3X_Z | C3X_V | C3X_UF);
    if (exp == -128 || man == 0) {
        if (man != 0) *st |= C3X_UF | C3X_LUF;
    } else {
        if (man > 0) cnt = c3x_clz32((uint32_t)man);
        else cnt = c3x_clo32((uint32_t)man);
        man = cnt >= 32 ? 0 : (int32_t)((uint32_t)man << cnt);
        exp -= cnt;
        if (exp <= -128) { man = 0; exp = -128; *st |= C3X_UF | C3X_LUF; }
    }
    dst->man = (uint32_t)man;
    dst->exp = (int8_t)exp;
    c3x_or_nzf(st, dst);
}

/* RND (in place) */
static inline void c3x_rnd(c3x_reg *r, uint32_t *st) {
    int32_t man = (int32_t)r->man;
    C3X_CLR(st, C3X_N | C3X_V | C3X_UF);
    if (man < 0x7fffff80) {
        r->man = ((uint32_t)man + 0x80) & 0xffffff00u;
        c3x_or_nuf(st, r);
    } else if (r->exp < 127) {
        r->man = ((uint32_t)man + 0x80) & 0x7fffff00u;
        r->exp = (int8_t)(r->exp + 1);
        c3x_or_nuf(st, r);
    } else {
        r->man = 0x7fffff00u;
        *st |= C3X_V | C3X_LV;
    }
}

/* host conversion, for debugging and logs only (lifted code never uses it) */
static inline double c3x_to_double(c3x_reg r) {
    double m;
    int e;
    if (r.exp == -128) return 0.0;
    /* 1.31 mantissa with the implied bit: positive 1 + man/2^31, negative -2 + (man & 0x7fffffff)/2^31 */
    if ((int32_t)r.man >= 0) m = ((double)r.man + 2147483648.0) / 2147483648.0;
    else m = ((double)(int32_t)r.man - 2147483648.0) / 2147483648.0;
    for (e = r.exp; e > 0; e--) m *= 2.0;
    for (; e < 0; e++) m *= 0.5;
    return m;
}

#ifdef __cplusplus
}
#endif

#endif
