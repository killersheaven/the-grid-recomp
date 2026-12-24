// Minimal host shim so MAME's tms320c3x_dasm.cpp (BSD-3-Clause, Aaron Giles) builds standalone.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <ostream>
#include <vector>
#include <sstream>
#include <cstring>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef uint32_t offs_t;
namespace util {
template<typename T> inline auto fmt_arg(const T &v) { return v; }
inline const char *fmt_arg(const std::string &s) { return s.c_str(); }
template<typename... A> std::string string_format(const char *f, const A &... a) {
    char buf[512]; std::snprintf(buf, sizeof buf, f, fmt_arg(a)...); return buf; }
inline std::string string_format(const char *f) { return f; }
template<typename... A> void stream_format(std::ostream &s, const char *f, const A &... a) { s << string_format(f, a...); }
class disasm_interface {
public:
    struct data_buffer {
        const std::vector<u32> *w = nullptr; u32 base = 0;
        u32 r32(offs_t pc) const { u32 i = pc - base; return i < w->size() ? (*w)[i] : 0; }
    };
    enum : u32 { SUPPORTED = 0x80000000, STEP_OVER = 0x20000000, STEP_OUT = 0x40000000, STEP_COND = 0x10000000 };
    static u32 step_over_extra(u32 n) { return n << 16; }
    virtual ~disasm_interface() = default;
    virtual u32 opcode_alignment() const = 0;
    virtual offs_t disassemble(std::ostream &, offs_t, const data_buffer &, const data_buffer &) = 0;
};
}
