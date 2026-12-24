// float_test: compares runtime/c3x_float.h with MAME's own TMS320C3x float code (killersheaven).
// Build: python -I gen_mame_float.py <mame-src> <dir>/mame_float.inc
//        g++ -O2 -std=c++20 -I<dir> -I../../../runtime -o float_test float_test.cpp
// Run:   float_test [iterations]    (exit code 0 = every result and flag matched)
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include "c3x_float.h"

const int CFLAG = 0x0001, VFLAG = 0x0002, ZFLAG = 0x0004, NFLAG = 0x0008,
          UFFLAG = 0x0010, LVFLAG = 0x0020, LUFFLAG = 0x0040;

// stand-in for the parts of MAME's tms320c3x_device that the float code touches
struct tms320c3x_device {
    struct tmsreg {
        uint32_t i32[2];
        int32_t mantissa() const { return i32[0]; }
        int8_t exponent() const { return i32[1]; }
        void set_mantissa(int32_t man) { i32[0] = man; }
        void set_exponent(int8_t exp) { i32[1] = exp; }
    };
    enum { TMR_ST = 20 };
    tmsreg m_r[36];
    void int2float(tmsreg &srcdst);
    void float2int(tmsreg &srcdst, bool setflags);
    void negf(tmsreg &dst, tmsreg &src);
    void addf(tmsreg &dst, tmsreg &src1, tmsreg &src2);
    void subf(tmsreg &dst, tmsreg &src1, tmsreg &src2);
    void mpyf(tmsreg &dst, tmsreg &src1, tmsreg &src2);
    void norm(tmsreg &dst, tmsreg &src);
    void rnd(int dreg);
    void ldf(int dreg, uint32_t v);
    void ldf_short(int dreg, uint32_t op);
    uint32_t stf(int dreg);
};

#include "mame_float.inc"

void tms320c3x_device::rnd(int dreg) { RND(dreg); }
void tms320c3x_device::ldf(int dreg, uint32_t res) { LONG2FP(dreg, res); }
void tms320c3x_device::ldf_short(int dreg, uint32_t op) { SHORT2FP(dreg, op); }
uint32_t tms320c3x_device::stf(int dreg) { return FP2LONG(dreg); }

static std::mt19937_64 rng(0x5a2e05);
static uint32_t r32() { return (uint32_t)rng(); }

static uint32_t pick_man() {
    static const uint32_t edge[] = {0, 1, 0x7fffffff, 0x80000000, 0x80000001, 0xffffffff, 0x7fffff80,
                                    0x7fffff7f, 0x40000000, 0xc0000000, 0x00000100, 0xffffff00};
    switch (rng() % 4) {
    case 0: return edge[rng() % (sizeof(edge) / sizeof(edge[0]))];
    case 1: return r32() & 0xffffff00;                  // short-form values
    default: return r32();
    }
}
static int8_t pick_exp() {
    static const int8_t edge[] = {-128, -127, -126, 127, 126, 0, -1, 1, 30, 31, 32};
    if (rng() % 3 == 0) return edge[rng() % (sizeof(edge) / sizeof(edge[0]))];
    if (rng() % 2) return (int8_t)((int)(rng() % 64) - 32);
    return (int8_t)r32();
}

static long fails = 0, undefined_norm = 0;
static void check(const char *op, const tms320c3x_device::tmsreg &m, uint32_t mst,
                  const c3x_reg &c, uint32_t cst, uint32_t a0, int8_t a1, uint32_t b0, int8_t b1) {
    if (m.i32[0] == c.man && (int8_t)m.i32[1] == c.exp && mst == cst) return;
    if (fails++ < 20)
        std::printf("MISMATCH %s a=%08X/%d b=%08X/%d: mame %08X/%d st=%02X  ours %08X/%d st=%02X\n",
                    op, a0, a1, b0, b1, m.i32[0], (int8_t)m.i32[1], mst, c.man, c.exp, cst);
}

int main(int argc, char **argv) {
    long n = argc > 1 ? std::atol(argv[1]) : 2000000;
    static tms320c3x_device dev;
    auto &ST = dev.m_r[tms320c3x_device::TMR_ST].i32[0];
    for (long i = 0; i < n; i++) {
        uint32_t am = pick_man(), bm = pick_man(), st0 = r32() & 0xff;
        int8_t ae = pick_exp(), be = pick_exp();
        tms320c3x_device::tmsreg A{{am, (uint32_t)(int32_t)ae}}, B{{bm, (uint32_t)(int32_t)be}}, D{};
        c3x_reg a{am, ae}, b{bm, be}, d{};
        uint32_t st;
        // the two-operand ops
#define BIN(NAME, MAMECALL, OURS) \
        ST = st0; D = {}; MAMECALL; st = st0; d = {}; OURS; \
        check(NAME, D, ST, d, st, am, ae, bm, be);
        BIN("addf", dev.addf(D, A, B), c3x_addf(&d, a, b, &st))
        BIN("subf", dev.subf(D, A, B), c3x_subf(&d, a, b, &st))
        BIN("mpyf", dev.mpyf(D, A, B), c3x_mpyf(&d, a, b, &st))
        BIN("negf", dev.negf(D, A), c3x_negf(&d, &a, &st))
        // NORM of mantissa 0xFFFFFFFF makes MAME shift by 32 (undefined in C; the answer
        // depends on the compiler), so it isn't a reference there: counted, not compared
        if (am == 0xffffffffu && ae != -128) undefined_norm++;
        else { BIN("norm", dev.norm(D, A), c3x_norm(&d, a, &st)) }
        // in-place ops
        ST = st0; D = A; dev.int2float(D); st = st0; d = a; c3x_int2float(&d, &st);
        check("float", D, ST, d, st, am, ae, 0, 0);
        ST = st0; D = A; dev.float2int(D, true); st = st0; d = a; c3x_float2int(&d, &st, 1);
        check("fix", D, ST, d, st, am, ae, 0, 0);
        ST = st0; dev.m_r[0] = A; dev.rnd(0); st = st0; d = a; c3x_rnd(&d, &st);
        check("rnd", dev.m_r[0], ST, d, st, am, ae, 0, 0);
        // memory forms
        dev.ldf(1, am); c3x_from_long(&d, am);
        check("ldf", dev.m_r[1], 0, d, 0, am, 0, 0, 0);
        if (dev.stf(1) != c3x_to_long(&d) && fails++ < 20) std::printf("MISMATCH stf %08X\n", am);
        dev.ldf_short(2, am & 0xffff); c3x_from_short(&d, (uint16_t)am);
        check("ldf16", dev.m_r[2], 0, d, 0, am & 0xffff, 0, 0, 0);
    }
    // host conversion sanity (debug helper only)
    c3x_reg one{0, 0}, mtwo{0x80000000u, 0}, half{0, -1}, m15{0x80000000u, -1}, three{0x40000000u, 1};
    double v[] = {c3x_to_double(one), c3x_to_double(mtwo), c3x_to_double(half), c3x_to_double(m15), c3x_to_double(three)};
    if (v[0] != 1.0 || v[1] != -2.0 || v[2] != 0.5 || v[3] != -1.0 || v[4] != 3.0) {
        std::printf("MISMATCH to_double %g %g %g %g %g\n", v[0], v[1], v[2], v[3], v[4]);
        fails++;
    }
    std::printf("%ld cases x 11 ops: %ld mismatches (%ld NORM 0xFFFFFFFF cases skipped: undefined in MAME)\n",
                n, fails, undefined_norm);
    return fails ? 1 : 0;
}
