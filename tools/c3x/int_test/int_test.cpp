// int_test: compares runtime/c3x_cpu.h with MAME's own TMS320C3x integer, float,
// stack, and parallel op code (killersheaven).
// Build: python -I gen_mame_int.py <mame-src> mame_int.inc
//        g++ -O2 -std=c++20 -I. -I../../../runtime -o int_test int_test.cpp
// Run:   int_test [iterations]    (exit code 0 = every register, flag, memory word and address matched)
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include "c3x_cpu.h"

const uint32_t CFLAG = 0x0001, VFLAG = 0x0002, ZFLAG = 0x0004, NFLAG = 0x0008, UFFLAG = 0x0010,
               LVFLAG = 0x0020, LUFFLAG = 0x0040, OVMFLAG = 0x0080;

namespace util {
template <typename T> constexpr T sext(T value, unsigned width) {
    return T(std::make_signed_t<T>(value << (8 * sizeof(T) - width)) >> (8 * sizeof(T) - width));
}
}
static inline int64_t mul_32x32(int32_t a, int32_t b) { return (int64_t)a * (int64_t)b; }

static uint32_t g_mem_mame[256], g_mem_ours[256];
static int g_special_mame = -1, g_special_ours = -1;

// stand-in for the parts of MAME's tms320c3x_device that this code touches
struct tms320c3x_device {
    struct tmsreg {
        uint32_t i32[2];
        int32_t mantissa() const { return (int32_t)i32[0]; }
        int8_t exponent() const { return (int8_t)i32[1]; }
        void set_mantissa(int32_t man) { i32[0] = (uint32_t)man; }
        void set_exponent(int8_t exp) { i32[1] = (uint32_t)(int32_t)exp; }
    };
    enum { TMR_R0 = 0, TMR_AR0 = 8, TMR_DP = 16, TMR_IR0, TMR_IR1, TMR_BK, TMR_SP, TMR_ST, TMR_IE, TMR_IF,
           TMR_IOF, TMR_RS, TMR_RE, TMR_RC, TMR_TEMP1 = 32, TMR_TEMP2 = 33, TMR_TEMP3 = 34 };
    tmsreg m_r[36];
    uint32_t m_bkmask;
    uint32_t RMEM(uint32_t a) { return g_mem_mame[a & 255]; }
    void WMEM(uint32_t a, uint32_t d) { g_mem_mame[a & 255] = d; }
    void update_special(int dreg) {          // MAME's BK rule; other registers just recorded
        if (dreg == TMR_BK) {
            uint32_t t = m_r[TMR_BK].i32[0];
            m_bkmask = t;
            while (t >>= 1) m_bkmask |= t;
        } else if (dreg == TMR_ST || dreg == TMR_IE || dreg == TMR_IF || dreg == TMR_IOF)
            g_special_mame = dreg;
    }
    void illegal(uint32_t) {}
    void unimplemented(uint32_t) {}
    void int2float(tmsreg &srcdst);
    void float2int(tmsreg &srcdst, bool setflags);
    void negf(tmsreg &dst, tmsreg &src);
    void addf(tmsreg &dst, tmsreg &src1, tmsreg &src2);
    void subf(tmsreg &dst, tmsreg &src1, tmsreg &src2);
    void mpyf(tmsreg &dst, tmsreg &src1, tmsreg &src2);
    void norm(tmsreg &dst, tmsreg &src);
#define X(n) uint32_t n(uint32_t op, uint8_t ar);
    X(mod00_d) X(mod01_d) X(mod02_d) X(mod03_d) X(mod04_d) X(mod05_d) X(mod06_d) X(mod07_d)
    X(mod00_1) X(mod01_1) X(mod02_1) X(mod03_1) X(mod04_1) X(mod05_1) X(mod06_1) X(mod07_1)
    X(mod08) X(mod09) X(mod0a) X(mod0b) X(mod0c) X(mod0d) X(mod0e) X(mod0f)
    X(mod10) X(mod11) X(mod12) X(mod13) X(mod14) X(mod15) X(mod16) X(mod17) X(mod18)
#undef X
#define XD(n) uint32_t n(uint32_t op, uint8_t ar, uint32_t *&defptrptr);
    XD(mod00_1_def) XD(mod01_1_def) XD(mod02_1_def) XD(mod03_1_def)
    XD(mod04_1_def) XD(mod05_1_def) XD(mod06_1_def) XD(mod07_1_def)
    XD(mod08_def) XD(mod09_def) XD(mod0a_def) XD(mod0b_def)
    XD(mod0c_def) XD(mod0d_def) XD(mod0e_def) XD(mod0f_def)
    XD(mod10_def) XD(mod11_def) XD(mod12_def) XD(mod13_def)
    XD(mod14_def) XD(mod15_def) XD(mod16_def) XD(mod17_def) XD(mod18_def)
#undef XD
    uint32_t modillegal(uint32_t, uint8_t) { return 0; }
    uint32_t modillegal_def(uint32_t, uint8_t, uint32_t *&) { return 0; }
    static uint32_t (tms320c3x_device::*const s_indirect_1[0x20])(uint32_t, uint8_t);
    static uint32_t (tms320c3x_device::*const s_indirect_1_def[0x20])(uint32_t, uint8_t, uint32_t *&);
    void rol(uint32_t op); void rolc(uint32_t op); void ror(uint32_t op); void rorc(uint32_t op);
    void pop(uint32_t op); void popf(uint32_t op); void push(uint32_t op); void pushf(uint32_t op);
    void absf_reg(uint32_t op); void absf_dir(uint32_t op);
    void cmpf_reg(uint32_t op); void cmpf_dir(uint32_t op);
    void fix_reg(uint32_t op); void fix_dir(uint32_t op); void float_reg(uint32_t op);
    void lde_reg(uint32_t op); void lde_dir(uint32_t op); void lde_imm(uint32_t op);
    void ldf_reg(uint32_t op); void ldf_dir(uint32_t op); void ldf_imm(uint32_t op);
    void ldm_reg(uint32_t op); void ldm_dir(uint32_t op); void ldm_imm(uint32_t op);
    void rnd_reg(uint32_t op);
    void mpyaddf_0(uint32_t op); void mpyaddf_1(uint32_t op); void mpyaddf_2(uint32_t op); void mpyaddf_3(uint32_t op);
    void mpysubf_0(uint32_t op); void mpysubf_1(uint32_t op); void mpysubf_2(uint32_t op); void mpysubf_3(uint32_t op);
    void mpyaddi_0(uint32_t op); void mpyaddi_1(uint32_t op); void mpyaddi_2(uint32_t op); void mpyaddi_3(uint32_t op);
    void mpysubi_0(uint32_t op); void mpysubi_1(uint32_t op); void mpysubi_2(uint32_t op); void mpysubi_3(uint32_t op);
    void stfstf(uint32_t op); void stisti(uint32_t op); void ldfldf(uint32_t op); void ldildi(uint32_t op);
    void absfstf(uint32_t op); void absisti(uint32_t op); void addf3stf(uint32_t op); void addi3sti(uint32_t op);
    void and3sti(uint32_t op); void ash3sti(uint32_t op); void fixsti(uint32_t op); void floatstf(uint32_t op);
    void ldfstf(uint32_t op); void ldisti(uint32_t op); void lsh3sti(uint32_t op); void mpyf3stf(uint32_t op);
    void mpyi3sti(uint32_t op); void negfstf(uint32_t op); void negisti(uint32_t op); void notsti(uint32_t op);
    void or3sti(uint32_t op); void subf3stf(uint32_t op); void subi3sti(uint32_t op); void xor3sti(uint32_t op);
    bool condition(int which);
    void run(int which, int dreg, uint32_t a, uint32_t b);
};

#include "mame_int.inc"

uint32_t (tms320c3x_device::*const tms320c3x_device::s_indirect_1[0x20])(uint32_t, uint8_t) = {
    &tms320c3x_device::mod00_1, &tms320c3x_device::mod01_1, &tms320c3x_device::mod02_1, &tms320c3x_device::mod03_1,
    &tms320c3x_device::mod04_1, &tms320c3x_device::mod05_1, &tms320c3x_device::mod06_1, &tms320c3x_device::mod07_1,
    &tms320c3x_device::mod08, &tms320c3x_device::mod09, &tms320c3x_device::mod0a, &tms320c3x_device::mod0b,
    &tms320c3x_device::mod0c, &tms320c3x_device::mod0d, &tms320c3x_device::mod0e, &tms320c3x_device::mod0f,
    &tms320c3x_device::mod10, &tms320c3x_device::mod11, &tms320c3x_device::mod12, &tms320c3x_device::mod13,
    &tms320c3x_device::mod14, &tms320c3x_device::mod15, &tms320c3x_device::mod16, &tms320c3x_device::mod17,
    &tms320c3x_device::mod18, &tms320c3x_device::modillegal, &tms320c3x_device::modillegal, &tms320c3x_device::modillegal,
    &tms320c3x_device::modillegal, &tms320c3x_device::modillegal, &tms320c3x_device::modillegal, &tms320c3x_device::modillegal
};
uint32_t (tms320c3x_device::*const tms320c3x_device::s_indirect_1_def[0x20])(uint32_t, uint8_t, uint32_t *&) = {
    &tms320c3x_device::mod00_1_def, &tms320c3x_device::mod01_1_def, &tms320c3x_device::mod02_1_def, &tms320c3x_device::mod03_1_def,
    &tms320c3x_device::mod04_1_def, &tms320c3x_device::mod05_1_def, &tms320c3x_device::mod06_1_def, &tms320c3x_device::mod07_1_def,
    &tms320c3x_device::mod08_def, &tms320c3x_device::mod09_def, &tms320c3x_device::mod0a_def, &tms320c3x_device::mod0b_def,
    &tms320c3x_device::mod0c_def, &tms320c3x_device::mod0d_def, &tms320c3x_device::mod0e_def, &tms320c3x_device::mod0f_def,
    &tms320c3x_device::mod10_def, &tms320c3x_device::mod11_def, &tms320c3x_device::mod12_def, &tms320c3x_device::mod13_def,
    &tms320c3x_device::mod14_def, &tms320c3x_device::mod15_def, &tms320c3x_device::mod16_def, &tms320c3x_device::mod17_def,
    &tms320c3x_device::mod18_def, &tms320c3x_device::modillegal_def, &tms320c3x_device::modillegal_def, &tms320c3x_device::modillegal_def,
    &tms320c3x_device::modillegal_def, &tms320c3x_device::modillegal_def, &tms320c3x_device::modillegal_def, &tms320c3x_device::modillegal_def
};

void tms320c3x_device::run(int which, int dreg, uint32_t a, uint32_t b) {
    switch (which) {
    case 0: ABSI(dreg, a); break;
    case 1: ADDC(dreg, a, b); break;
    case 2: ADDI(dreg, a, b); break;
    case 3: AND(dreg, a, b); break;
    case 4: ANDN(dreg, a, ~b); break;
    case 5: ASH(dreg, a, b); break;
    case 6: CMPI(a, b); break;
    case 7: LDI(dreg, a); break;
    case 8: LSH(dreg, a, b); break;
    case 9: MPYI(dreg, a, b); break;
    case 10: NEGB(dreg, a); break;
    case 11: NEGI(dreg, a); break;
    case 12: NOT(dreg, a); break;
    case 13: OR(dreg, a, b); break;
    case 14: SUBB(dreg, a, b); break;
    case 15: SUBC(dreg, a); break;
    case 16: SUBI(dreg, a, b); break;
    case 17: TSTB(a, b); break;
    case 18: XOR(dreg, a, b); break;
    case 19: rol((uint32_t)dreg << 16); break;
    case 20: rolc((uint32_t)dreg << 16); break;
    case 21: ror((uint32_t)dreg << 16); break;
    case 22: rorc((uint32_t)dreg << 16); break;
    case 23: pop((uint32_t)dreg << 16); break;
    }
}
static const char *const NAMES[] = {"ABSI", "ADDC", "ADDI", "AND", "ANDN", "ASH", "CMPI", "LDI", "LSH", "MPYI",
    "NEGB", "NEGI", "NOT", "OR", "SUBB", "SUBC", "SUBI", "TSTB", "XOR", "ROL", "ROLC", "ROR", "RORC", "POP"};
const int NOPS = 24;

// ours
extern "C" {
uint32_t c3x_host_read(c3x_cpu *, uint32_t a) { return g_mem_ours[a & 255]; }
void c3x_host_write(c3x_cpu *, uint32_t a, uint32_t d) { g_mem_ours[a & 255] = d; }
void c3x_host_special(c3x_cpu *, int reg) { g_special_ours = reg; }
}
static void run_ours(c3x_cpu *c, int which, int dreg, uint32_t a, uint32_t b) {
    switch (which) {
    case 0: c3x_absi(c, dreg, a); break;
    case 1: c3x_addc(c, dreg, a, b); break;
    case 2: c3x_addi(c, dreg, a, b); break;
    case 3: c3x_logic(c, dreg, a & b); break;
    case 4: c3x_logic(c, dreg, a & b); break;          // ANDN with b already inverted
    case 5: c3x_ash(c, dreg, a, b); break;
    case 6: c3x_cmpi(c, a, b); break;
    case 7: c3x_ldi(c, dreg, a); break;
    case 8: c3x_lsh(c, dreg, a, b); break;
    case 9: c3x_mpyi(c, dreg, a, b); break;
    case 10: c3x_negb(c, dreg, a); break;
    case 11: c3x_negi(c, dreg, a); break;
    case 12: c3x_logic(c, dreg, ~a); break;
    case 13: c3x_logic(c, dreg, a | b); break;
    case 14: c3x_subb(c, dreg, a, b); break;
    case 15: c3x_subc(c, dreg, a); break;
    case 16: c3x_subi(c, dreg, a, b); break;
    case 17: c3x_tstb(c, a, b); break;
    case 18: c3x_logic(c, dreg, a ^ b); break;
    case 19: c3x_rot(c, dreg, 1, 0); break;
    case 20: c3x_rot(c, dreg, 1, 1); break;
    case 21: c3x_rot(c, dreg, 0, 0); break;
    case 22: c3x_rot(c, dreg, 0, 1); break;
    case 23: c3x_ldi(c, dreg, c3x_pop(c)); break;
    }
}

static std::mt19937_64 rng(0xc32c32);
static uint32_t r32() { return (uint32_t)rng(); }
static uint32_t pick() {
    static const uint32_t edge[] = {0, 1, 2, 31, 32, 33, 0x3f, 0x40, 0x41, 0x7f, 0x80, 0xff, 0xffffffe0,
        0xffffffdf, 0xffffffff, 0x7fffffff, 0x80000000, 0x80000001, 0x00800000, 0xff800000, 0x007fffff};
    switch (rng() % 4) {
    case 0: return edge[rng() % (sizeof(edge) / sizeof(edge[0]))];
    case 1: return (uint32_t)((int32_t)(rng() % 200) - 100);
    default: return r32();
    }
}
static int8_t pick_exp() {
    static const int8_t edge[] = {-128, -127, -126, 127, 126, 0, -1, 1, 30, 31, 32};
    if (rng() % 3 == 0) return edge[rng() % (sizeof(edge) / sizeof(edge[0]))];
    return (int8_t)r32();
}

static long fails = 0;
static void fail(const char *what) {
    if (fails++ < 20) std::printf("MISMATCH %s\n", what);
}

static void init_state(tms320c3x_device &m, c3x_cpu &c) {
    for (int r = 0; r < 28; r++) {
        uint32_t man = pick();
        int8_t exp = pick_exp();
        m.m_r[r].i32[0] = c.r[r].man = man;
        m.m_r[r].i32[1] = (uint32_t)(int32_t)exp;
        c.r[r].exp = exp;
    }
    m.m_r[21].i32[0] = c.r[21].man = r32() & 0x3fff;
    uint32_t bk = rng() % 3 ? (r32() % 200) + 1 : r32();
    m.m_r[19].i32[0] = c.r[19].man = bk;
    uint32_t t = bk, mk = t; while (t >>= 1) mk |= t;
    m.m_bkmask = c.bkmask = mk;
    m.m_r[20].i32[0] = c.r[20].man = r32() & 255;
    for (int k = 0; k < 256; k++) g_mem_mame[k] = g_mem_ours[k] = pick();
    g_special_mame = g_special_ours = -1;
}

static void check_all(const char *tag, const tms320c3x_device &m, const c3x_cpu &c) {
    char buf[256];
    for (int r = 0; r < 28; r++) {
        if (m.m_r[r].i32[0] != c.r[r].man || (r < 8 && (int8_t)m.m_r[r].i32[1] != c.r[r].exp)) {
            std::snprintf(buf, sizeof buf, "%s reg %d: mame %08X/%d ours %08X/%d", tag, r,
                          m.m_r[r].i32[0], (int8_t)m.m_r[r].i32[1], c.r[r].man, c.r[r].exp);
            fail(buf);
            return;
        }
    }
    if (m.m_bkmask != c.bkmask || g_special_mame != g_special_ours) {
        std::snprintf(buf, sizeof buf, "%s: bkmask/special", tag);
        fail(buf);
        return;
    }
    if (std::memcmp(g_mem_mame, g_mem_ours, sizeof g_mem_mame) != 0) {
        std::snprintf(buf, sizeof buf, "%s: memory mismatch", tag);
        fail(buf);
    }
}

static void run_par_ours(c3x_cpu *c, int which, uint32_t op) {
    int m_hi = (op >> 11) & 31, ar_hi = (op >> 8) & 7;
    int m_lo = (op >> 3) & 31, ar_lo = op & 7;
    int s1 = (op >> 19) & 7, s2 = (op >> 16) & 7, d1 = (op >> 23) & 1, d2 = 2 | ((op >> 22) & 1);
    int d3op = (op >> 22) & 7;
    if (which < 16) {
        // MPY || ADD/SUB (float 0..7, int 8..15); deferred operand is op>>8
        uint32_t newar, ea3 = c3x_ea_calc(c, m_hi, ar_hi, 1, &newar);
        uint32_t w3 = c3x_host_read(c, ea3);
        uint32_t ea4 = c3x_ea(c, m_lo, ar_lo, 1);
        uint32_t w4 = c3x_host_read(c, ea4);
        int pat = which & 3;
        if (which < 8) {
            c3x_reg r1 = c->r[s1], r2 = c->r[s2], r3 = c3x_reg_long(w3), r4 = c3x_reg_long(w4);
            c3x_reg ma = pat == 2 ? r1 : r3, mb = pat == 0 ? r4 : (pat == 2 ? r2 : r1);
            c3x_reg aa = pat == 0 ? r1 : (pat == 1 ? r4 : (pat == 2 ? r3 : r2));
            c3x_reg ab = pat < 2 ? r2 : r4;
            if (which < 4) c3x_mpyaddf(c, d1, ma, mb, d2, aa, ab);
            else c3x_mpysubf(c, d1, ma, mb, d2, aa, ab);
        } else {
            uint32_t i1 = C3X_I(c, s1), i2 = C3X_I(c, s2);
            uint32_t ma = pat == 2 ? i1 : w3, mb = pat == 0 ? w4 : (pat == 2 ? i2 : i1);
            uint32_t aa = pat == 0 ? i1 : (pat == 1 ? w4 : (pat == 2 ? w3 : i2));
            uint32_t ab = pat < 2 ? i2 : w4;
            if (which < 12) c3x_mpyaddi(c, d1, ma, mb, d2, aa, ab);
            else c3x_mpysubi(c, d1, ma, mb, d2, aa, ab);
        }
        if (c3x_mode_modifies(m_hi)) C3X_I(c, C3X_AR0 + ar_hi) = newar;
    } else if (which < 20) {
        // stfstf, stisti, ldfldf, ldildi; deferred operand is op>>8
        uint32_t newar, ea1 = c3x_ea_calc(c, m_hi, ar_hi, 1, &newar);
        if (which == 16) {
            c3x_host_write(c, ea1, c3x_to_long(&c->r[s2]));
            c3x_host_write(c, c3x_ea(c, m_lo, ar_lo, 1), c3x_to_long(&c->r[d3op]));
        } else if (which == 17) {
            c3x_host_write(c, ea1, C3X_I(c, s2));
            c3x_host_write(c, c3x_ea(c, m_lo, ar_lo, 1), C3X_I(c, d3op));
        } else if (which == 18) {
            uint32_t v1 = c3x_host_read(c, ea1);
            c3x_from_long(&c->r[s1], v1);
            uint32_t v2 = c3x_host_read(c, c3x_ea(c, m_lo, ar_lo, 1));
            c3x_from_long(&c->r[d3op], v2);
        } else {
            C3X_I(c, s1) = c3x_host_read(c, ea1);
            C3X_I(c, d3op) = c3x_host_read(c, c3x_ea(c, m_lo, ar_lo, 1));
        }
        if (c3x_mode_modifies(m_hi)) C3X_I(c, C3X_AR0 + ar_hi) = newar;
    } else {
        // 3op || store (20..39): store reg read first, load operand op is deferred, store operand op>>8 immediate
        int k = which - 20;
        int stf = (k == 0 || k == 2 || k == 7 || k == 8 || k == 11 || k == 13 || k == 17);
        uint32_t stval = stf ? c3x_to_long(&c->r[s2]) : C3X_I(c, s2);
        uint32_t newar, ea2 = c3x_ea_calc(c, m_lo, ar_lo, 1, &newar);
        uint32_t w2 = c3x_host_read(c, ea2);
        switch (k) {
        case 0: c3x_absf(c, d3op, c3x_reg_long(w2)); break;
        case 1: c3x_absi(c, d3op, w2); break;
        case 2: c3x_addf_op(c, d3op, c->r[s1], c3x_reg_long(w2)); break;
        case 3: c3x_addi(c, d3op, C3X_I(c, s1), w2); break;
        case 4: c3x_logic(c, d3op, C3X_I(c, s1) & w2); break;
        case 5: c3x_ash(c, d3op, w2, C3X_I(c, s1)); break;
        case 6: c3x_fix_par(c, d3op, w2); break;
        case 7: c3x_float(c, d3op, w2); break;
        case 8: c3x_from_long(&c->r[d3op], w2); break;
        case 9: C3X_I(c, d3op) = w2; break;
        case 10: c3x_lsh(c, d3op, w2, C3X_I(c, s1)); break;
        case 11: c3x_mpyf_op(c, d3op, c->r[s1], c3x_reg_long(w2)); break;
        case 12: c3x_mpyi(c, d3op, C3X_I(c, s1), w2); break;
        case 13: c3x_negf_op(c, d3op, c3x_reg_long(w2)); break;
        case 14: c3x_negi(c, d3op, w2); break;
        case 15: c3x_logic(c, d3op, ~w2); break;
        case 16: c3x_logic(c, d3op, C3X_I(c, s1) | w2); break;
        case 17: c3x_subf_op(c, d3op, c3x_reg_long(w2), c->r[s1]); break;
        case 18: c3x_subi(c, d3op, w2, C3X_I(c, s1)); break;
        case 19: c3x_logic(c, d3op, C3X_I(c, s1) ^ w2); break;
        }
        c3x_host_write(c, c3x_ea(c, m_hi, ar_hi, 1), stval);
        if (c3x_mode_modifies(m_lo)) C3X_I(c, C3X_AR0 + ar_lo) = newar;
    }
}

int main(int argc, char **argv) {
    long n = argc > 1 ? std::atol(argv[1]) : 1000000;
    static tms320c3x_device m;
    static c3x_cpu c;
    char buf[256];
    // 1. integer ops: random registers, ST (with OVM), destination 0-27
    for (long i = 0; i < n; i++) {
        int which = rng() % NOPS, dreg = rng() % 28;
        if (which == 23 && (dreg == 20)) dreg = 0;       // POP SP: skip alias
        uint32_t a = pick(), b = pick();
        init_state(m, c);
        m.run(which, dreg, a, b);
        run_ours(&c, which, dreg, a, b);
        check_all(NAMES[which], m, c);
    }
    long opfails = fails;

    // 2. conditions: every ST flag combination, every condition
    for (uint32_t st = 0; st < 0x4000; st++)
        for (int w = 0; w < 32; w++) {
            m.m_r[21].i32[0] = c.r[21].man = st;
            if (m.condition(w) != (bool)c3x_cond(&c, w)) {
                std::snprintf(buf, sizeof buf, "cond %d st=%04X", w, st);
                fail(buf);
            }
        }
    long condfails = fails - opfails;

    // 3. indirect modes 0-24, displacement d (general) and 1 (3-operand/parallel)
    typedef uint32_t (tms320c3x_device::*modfn)(uint32_t, uint8_t);
    static const modfn md[25] = {&tms320c3x_device::mod00_d, &tms320c3x_device::mod01_d, &tms320c3x_device::mod02_d,
        &tms320c3x_device::mod03_d, &tms320c3x_device::mod04_d, &tms320c3x_device::mod05_d, &tms320c3x_device::mod06_d,
        &tms320c3x_device::mod07_d, &tms320c3x_device::mod08, &tms320c3x_device::mod09, &tms320c3x_device::mod0a,
        &tms320c3x_device::mod0b, &tms320c3x_device::mod0c, &tms320c3x_device::mod0d, &tms320c3x_device::mod0e,
        &tms320c3x_device::mod0f, &tms320c3x_device::mod10, &tms320c3x_device::mod11, &tms320c3x_device::mod12,
        &tms320c3x_device::mod13, &tms320c3x_device::mod14, &tms320c3x_device::mod15, &tms320c3x_device::mod16,
        &tms320c3x_device::mod17, &tms320c3x_device::mod18};
    static const modfn m1[8] = {&tms320c3x_device::mod00_1, &tms320c3x_device::mod01_1, &tms320c3x_device::mod02_1,
        &tms320c3x_device::mod03_1, &tms320c3x_device::mod04_1, &tms320c3x_device::mod05_1, &tms320c3x_device::mod06_1,
        &tms320c3x_device::mod07_1};
    for (long i = 0; i < n; i++) {
        int mode = rng() % 25, ar = rng() % 8, one = rng() % 2;
        uint32_t op = r32();
        uint32_t disp = one ? 1 : (op & 0xff);
        init_state(m, c);
        modfn f = (one && mode < 8) ? m1[mode] : md[mode];
        uint32_t ea_m = (m.*f)(op, (uint8_t)ar);
        uint32_t ea_c = c3x_ea(&c, mode, ar, disp);
        if (ea_m != ea_c || m.m_r[8 + ar].i32[0] != c.r[8 + ar].man) {
            std::snprintf(buf, sizeof buf, "mode %d%s ar=%d: mame ea %08X ar %08X  ours ea %08X ar %08X", mode,
                          one ? "_1" : "_d", ar, ea_m, m.m_r[8 + ar].i32[0], ea_c, c.r[8 + ar].man);
            fail(buf);
        }
    }
    long modefails = fails - opfails - condfails;

    // 4. float / stack wrapper ops (ABSF, CMPF, FIX, FLOAT, LDE, LDF, LDM, POPF, PUSHF, RND)
    for (long i = 0; i < n; i++) {
        int which = rng() % 18;
        int dreg = (which == 4 || which == 5) ? (rng() % 28) : (rng() % 8);
        int sreg = (which == 6) ? (rng() % 28) : (rng() % 8);
        uint16_t imm = (uint16_t)r32();
        uint32_t op = ((uint32_t)dreg << 16) | (which == 1 || which == 3 || which == 5 || which == 8 || which == 11 || which == 14 ? (imm & 255) : (which == 9 || which == 12 || which == 15 ? imm : sreg));
        init_state(m, c);
        uint32_t dir = ((C3X_I(&c, C3X_DP) & 0xff) << 16) | (op & 0xffff);
        switch (which) {
        case 0: m.absf_reg(op); c3x_absf(&c, dreg, c.r[sreg]); break;
        case 1: m.absf_dir(op); c3x_absf(&c, dreg, c3x_reg_long(c3x_host_read(&c, dir))); break;
        case 2: m.cmpf_reg(op); c3x_cmpf(&c, c.r[dreg], c.r[sreg]); break;
        case 3: m.cmpf_dir(op); c3x_cmpf(&c, c.r[dreg], c3x_reg_long(c3x_host_read(&c, dir))); break;
        case 4: m.fix_reg(op); c3x_fix(&c, dreg, c.r[sreg]); break;
        case 5: m.fix_dir(op); c3x_fix(&c, dreg, c3x_reg_long(c3x_host_read(&c, dir))); break;
        case 6: m.float_reg(op); c3x_float(&c, dreg, C3X_I(&c, sreg)); break;
        case 7: m.lde_reg(op); c3x_lde(&c, dreg, c.r[sreg]); break;
        case 8: m.lde_dir(op); c3x_lde(&c, dreg, c3x_reg_long(c3x_host_read(&c, dir))); break;
        case 9: m.lde_imm(op); c3x_lde(&c, dreg, c3x_reg_short(imm)); break;
        case 10: m.ldf_reg(op); c3x_ldf(&c, dreg, c.r[sreg]); break;
        case 11: m.ldf_dir(op); c3x_ldf(&c, dreg, c3x_reg_long(c3x_host_read(&c, dir))); break;
        case 12: m.ldf_imm(op); c3x_ldf(&c, dreg, c3x_reg_short(imm)); break;
        case 13: m.ldm_reg(op); c3x_ldm(&c, dreg, c.r[sreg].man); break;
        case 14: m.ldm_dir(op); c3x_ldm(&c, dreg, c3x_host_read(&c, dir)); break;
        case 15: m.ldm_imm(op); c3x_ldm(&c, dreg, c3x_reg_short(imm).man); break;
        case 16: m.popf(op); c3x_popf(&c, dreg); break;
        case 17: m.pushf(op); c3x_pushf(&c, dreg); break;
        }
        check_all("fpwrap", m, c);
    }
    long fpfails = fails - opfails - condfails - modefails;

    // 5. all 40 parallel ops with randomized AR aliasing (50% same AR!) and deferred updates
    typedef void (tms320c3x_device::*parfn)(uint32_t);
    static const parfn par_mame[40] = {
        &tms320c3x_device::mpyaddf_0, &tms320c3x_device::mpyaddf_1, &tms320c3x_device::mpyaddf_2, &tms320c3x_device::mpyaddf_3,
        &tms320c3x_device::mpysubf_0, &tms320c3x_device::mpysubf_1, &tms320c3x_device::mpysubf_2, &tms320c3x_device::mpysubf_3,
        &tms320c3x_device::mpyaddi_0, &tms320c3x_device::mpyaddi_1, &tms320c3x_device::mpyaddi_2, &tms320c3x_device::mpyaddi_3,
        &tms320c3x_device::mpysubi_0, &tms320c3x_device::mpysubi_1, &tms320c3x_device::mpysubi_2, &tms320c3x_device::mpysubi_3,
        &tms320c3x_device::stfstf, &tms320c3x_device::stisti, &tms320c3x_device::ldfldf, &tms320c3x_device::ldildi,
        &tms320c3x_device::absfstf, &tms320c3x_device::absisti, &tms320c3x_device::addf3stf, &tms320c3x_device::addi3sti,
        &tms320c3x_device::and3sti, &tms320c3x_device::ash3sti, &tms320c3x_device::fixsti, &tms320c3x_device::floatstf,
        &tms320c3x_device::ldfstf, &tms320c3x_device::ldisti, &tms320c3x_device::lsh3sti, &tms320c3x_device::mpyf3stf,
        &tms320c3x_device::mpyi3sti, &tms320c3x_device::negfstf, &tms320c3x_device::negisti, &tms320c3x_device::notsti,
        &tms320c3x_device::or3sti, &tms320c3x_device::subf3stf, &tms320c3x_device::subi3sti, &tms320c3x_device::xor3sti
    };
    for (long i = 0; i < n; i++) {
        int which = rng() % 40;
        int m_hi = rng() % 25, m_lo = rng() % 25;
        int ar_hi = rng() % 8, ar_lo = (rng() % 2) ? ar_hi : (rng() % 8);  // force 50% AR aliasing!
        uint32_t op = ((r32() & 0xff) << 16) | ((uint32_t)m_hi << 11) | ((uint32_t)ar_hi << 8)
                      | ((uint32_t)m_lo << 3) | (uint32_t)ar_lo;
        init_state(m, c);
        (m.*par_mame[which])(op);
        run_par_ours(&c, which, op);
        std::snprintf(buf, sizeof buf, "par[%d]", which);
        check_all(buf, m, c);
    }
    long parfails = fails - opfails - condfails - modefails - fpfails;

    std::printf("ops: %ld cases, %ld mismatches; conditions: %ld mismatches; addressing: %ld cases, %ld mismatches; "
                "fp/stack: %ld cases, %ld mismatches; parallel(40 ops): %ld cases, %ld mismatches\n",
                n, opfails, condfails, n, modefails, n, fpfails, n, parfails);
    return fails ? 1 : 0;
}
